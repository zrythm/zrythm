<!---
SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
SPDX-License-Identifier: FSFAP
-->

# Processor & Plugin Parameter Infrastructure

## 1. Overview

Parameters flow through these layers, each with a clear responsibility:

```mermaid
graph TD
    PP["<b>ProcessorParameter</b><br/>Owns the value<br/>[0,1] normalized"]
    PB["<b>ProcessorBase</b><br/>Processes the parameters<br/>in process_block()"]
    NW["<b>NodeWiring</b><br/>Holds the parameter changes<br/>of the current cycle"]
    PL["<b>Plugin</b><br/>Bidirectional sync<br/>Feedback prevention"]
    AD["<b>Adapter</b><br/>Format-specific<br/>event conversion"]
    PG["<b>Plugin Instance</b><br/>CLAP / VST3 / AU"]

    PP -->|"take_change()"| PB
    PB -->|"add_parameter_change()"| NW
    NW -->|"parameter_changes()"| PL
    PL -->|"changed params"| AD
    AD -->|"format events"| PG
    PG -->|"output events"| AD
    AD -->|"param_sync_"| PL
    PL -->|"flush timer → setBaseValue()"| PP

    style PP fill:#e8f5e9
    style PB fill:#e3f2fd
    style NW fill:#e8eaf6
    style PL fill:#fff3e0
    style AD fill:#fce4ec
```

| Layer | Source | Owns |
|-------|--------|------|
| **ProcessorParameter** | `src/dsp/parameter.h` | The parameter value, the last reported value, range metadata, Qt signals |
| **ProcessorBase** | `src/dsp/processor_base.h` | The parameter loop of the processing cycle |
| **NodeWiring** | `src/dsp/graph_node.h` | The parameter changes of the current cycle |
| **Plugin** | `src/plugins/plugin.h` | Bidirectional sync state, cross-thread bridge |
| **Adapter** | `src/plugins/clap_plugin.*`, `juce_plugin.*` | Format-specific event conversion |

## 2. ProcessorParameter

Each parameter is a normalized float in \[0, 1\] with an associated `ParameterRange`
(linear, toggle, integer) that maps between normalized and display values.

### Value pipeline

During each audio cycle, `process_block()` computes the final value through three
stages:

1. **Base value** — set by the user via UI or restored from JSON (`setBaseValue()`)
2. **Automation** — if an automation track is connected, its value overrides the base
3. **Modulation** — if a CV/modulation source is connected, its signal offsets the
   automated value

The result is exposed via `currentValue()`. The intermediate value (after automation,
before modulation) is available via `valueAfterAutomationApplied()`.

### Thread boundary

`setBaseValue()` is called from the main thread and emits Qt signals.
`process_block()` runs on the audio thread and reads the base value through an
`std::atomic<float>`. No Qt signals are emitted from the audio thread.

## 3. ProcessorBase

`ProcessorBase` owns a collection of parameters, ports, and a processing cache that
holds pointers to the live objects used during audio processing.

### Parameter changes

Each parameter keeps the modulated value reported for it by the last cycle
(`ProcessorParameter::take_change()`). The record of the node keeps the list of
the parameters that changed in the current cycle
(`NodeWiring::parameter_changes()`). The parameter loop of `process_block()` fills
it:

```
for each parameter:
    parameter.process()                 // apply automation + modulation
    change = parameter.take_change(i)   // compare with the last reported value
    if change: wiring.add_parameter_change(change)
```

Each change holds the position of the parameter in the record, its modulated
value and the parameter. After `custom_process_block()` returns (the adapter has
consumed the changes), the list is cleared.

The list is filled and read on the audio thread only. Its capacity is reserved
when the record is built or copied, so a change of every parameter in one cycle
does not allocate. Finalizing a graph writes no state of the processor.

## 4. Plugin

`Plugin` extends `ProcessorBase` with bidirectional synchronization state and a
main-thread flush mechanism.

### ParamSync

Each parameter has a `ParamSync::Entry`:

| Field | Thread | Purpose |
|-------|--------|---------|
| `last_from_plugin` | Audio only | One-shot feedback prevention guard |
| `pending_value` | Audio → Main | Cross-thread bridge (`atomic<float>`, -1.f sentinel) |

**Feedback prevention**: When the plugin reports a value X, `last_from_plugin` is set
to X. On the next audio cycle, if the computed value matches X, the adapter skips
sending X back to the plugin and consumes the guard (resets to -1.f). This breaks
the feedback loop after exactly one cycle.

**Cross-thread bridge**: The audio thread stores the plugin-reported value in
`pending_value` with release ordering. A QTimer (~20ms) on the main thread exchanges
it with -1.f and calls `setBaseValue()`, which emits Qt signals for the UI.

### Flush timer

`flush_plugin_values()` iterates all `param_sync_` entries, exchanges any non-sentinel
`pending_value`, and calls `setBaseValue()`. This is the only path from
plugin-reported values to Qt signals.

## 5. Adapter Patterns

All plugin adapters follow the same contract:

### Host → Plugin

Iterate `wiring.parameter_changes()` (the record of the node), apply feedback
prevention, convert to format-specific events:

| Adapter | Method | Sends |
|---------|--------|-------|
| ClapPlugin | `generate_changed_param_input_events()` | `CLAP_EVENT_PARAM_VALUE` |
| JucePlugin | `sync_changed_params_to_juce()` | `juce_param->setValue()` |
| Lv2Plugin | `Lv2PluginImpl::apply_changed_param_values()` | `patch:Set` messages and control input values |
| Vst3Plugin | the parameter loop of `process_impl()` | points of `IParameterChanges` |
| FaustPlugin | `sync_params_to_zones()` | control zone values |

### Plugin → Host

Store plugin-reported values in `param_sync_`:

| Adapter | When | How |
|---------|------|-----|
| ClapPlugin | During `process()` output events | Write `pending_value` + `last_from_plugin` |
| JucePlugin | `parameterValueChanged()` callback | Write `pending_value`; set `last_from_plugin` only on audio thread |

JUCE's callback fires on both threads. On the audio thread (during `processBlock`),
the feedback guard is set. On the message thread (UI interaction), `flush_plugin_values()`
is called directly for immediate feedback.

### Main-thread param flush (CLAP-specific)

CLAP has a `paramsFlush()` mechanism that allows parameter exchange without running
the full audio pipeline. `paramFlushOnMainThread()` sends all current `baseValue()`s
to the plugin and flushes any pending plugin values. JUCE has no equivalent — it
only exchanges parameters during `processBlock()`.

## 6. Common Flows

### User edits a parameter in the DAW UI

```mermaid
sequenceDiagram
    participant UI as QML UI
    participant PP as ProcessorParameter
    participant PB as ProcessorBase
    participant AD as Adapter
    participant PG as Plugin

    UI->>PP: setBaseValue(X)
    Note over PB: Next audio cycle
    PB->>PB: take_change: last reported=old, current=X → change!
    AD->>PG: format event(X)
```

### User tweaks plugin GUI knob

```mermaid
sequenceDiagram
    participant PG as Plugin
    participant AD as Adapter
    participant PS as ParamSync
    participant PP as ProcessorParameter

    rect rgb(255,230,230)
        Note over PG,PS: Audio cycle N
        PG->>AD: output event(0.8)
        AD->>PS: pending_value=0.8, last_from_plugin=0.8
    end

    rect rgb(230,255,230)
        Note over PS,PP: Main thread (flush timer)
        PS->>PP: setBaseValue(0.8)
    end

    rect rgb(230,230,255)
        Note over PG,PS: Audio cycle N+k
        Note over AD: modulated=0.8 == last_from_plugin → SKIP
        Note over PS: guard consumed → -1.f
    end
```

### Automation during playback

```mermaid
sequenceDiagram
    participant AT as Automation
    participant PP as ProcessorParameter
    participant PB as ProcessorBase
    participant AD as Adapter
    participant PG as Plugin

    Note over PB: Cycle N
    PB->>PP: process() → automation → 0.7
    PB->>PB: last reported=0.5, current=0.7 → change!
    AD->>PG: send 0.7

    Note over PB: Cycle N+1
    PB->>PP: process() → automation → 0.7
    PB->>PB: last reported=0.7, current=0.7 → no change
    Note over AD: nothing to send
```

## 7. Thread Safety

| State | Thread | Mechanism |
|-------|--------|-----------|
| `base_value_` write | Main | `std::atomic<float>` |
| `base_value_` read | Audio | `std::atomic<float>` |
| Last reported value (`ProcessorParameter`) | Audio only, after construction and deserialization | Plain float, no synchronization |
| Parameter change list (`NodeWiring`) | Audio only | Only `process_block()` of the processor of the node touches it; its capacity is reserved before a cycle runs on the record |
| `last_from_plugin` | Audio only | Plain float, no synchronization |
| `pending_value` store | Audio | `std::memory_order_release` |
| `pending_value` exchange | Main | `std::memory_order_acq_rel` |
| `setBaseValue()` + Qt signals | Main only | Enforced by design |

The sentinel value -1.f is used throughout for "no value" since normalized parameter
values are always \[0, 1\]. This avoids NaN, which is incompatible with `-ffast-math`.

## 8. Future Work

### Gesture support

When a user begins adjusting a parameter in the plugin GUI, the host should suppress
automation on that parameter until the gesture ends. This can be added with:

- An `std::atomic<bool> gesture_active` flag on `ParamSync::Entry`
- A `should_suppress_automation_for_param()` virtual hook on `ProcessorBase` that
  `process_block()` checks before applying automation
- CLAP's `CLAP_EVENT_PARAM_GESTURE_BEGIN/END` and JUCE's
  `parameterGestureChanged()` would set/clear the flag

This is a minor addition (~20 lines) that fits cleanly into the existing architecture.
