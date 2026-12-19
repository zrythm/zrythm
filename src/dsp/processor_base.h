// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <ranges>
#include <unordered_set>
#include <vector>

#include "dsp/graph.h"
#include "dsp/graph_node.h"
#include "dsp/parameter.h"
#include "dsp/port_all.h"
#include "utils/uuid_identifiable_object.h"
#include "utils/views.h"

#include <QObject>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::dsp
{

DEFINE_UUID_TYPE (ProcessorBaseUuid)

/**
 * @brief A base class for processors in the DSP graph.
 *
 * Processors are UUID-identifiable QObjects: plugin hosts reference them by
 * UUID (e.g. track insert slots), and the QObject base lets them take part in
 * signal/slot connections and expose QML API.
 *
 * @note Custom connections to processors should only be made on their output
 * ports (because input ports are clared after processing processors).
 */
class ProcessorBase
    : public utils::UuidIdentifiableObject,
      public dsp::graph::IProcessable
{
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE ("")

public:
  DEFINE_UUID_IDENTITY (ProcessorBaseUuid)
  /**
   * @brief Tracks parameter value changes across processing cycles.
   *
   * Built during the parameter loop in process_block(). When the wiring of
   * the node of the processor is completed, previously unseen parameters
   * are seeded from their base value and already-tracked parameters keep
   * their last known value, so parameters whose values have not changed
   * since then (e.g., values that originate from a plugin itself) are not
   * reported.
   *
   * Only valid to read during custom_process_block(); cleared afterward.
   */
  struct ParameterChangeTracker
  {
    struct Change
    {
      size_t                    index{};
      float                     base_value{};
      float                     automated_value{};
      float                     modulated_value{};
      dsp::ProcessorParameter * param{};
    };

    /** Returns the changes accumulated during the current cycle. */
    const auto &changes () const { return changes_; }

  private:
    friend class ProcessorBase;

    /** Changes accumulated during the current cycle's parameter loop. */
    std::vector<Change> changes_;

    /** Last known modulated value per parameter. */
    struct TrackedValue
    {
      dsp::ProcessorParameter * param{};
      float                     modulated_value{};
    };

    /** Previously tracked values, parallel to the node's parameters. */
    std::vector<TrackedValue> prev_values_;

    /**
     * Reseeds tracking for the given parameters.
     *
     * Parameters seen for the first time are seeded from their base value
     * (the effective value before automation/modulation is applied);
     * already-tracked parameters keep their previous value so that edits
     * made since the last process cycle are still detected. An entry with a
     * null parameter only keeps its position: no change is recorded for it.
     *
     * @pre No processing cycle is in progress.
     */
    void prepare (std::span<const graph::NodeWiring::Parameter> params);

    /** Compares current modulated value against previous cycle; records a
     * Change if different. Called once per parameter per process_block(). */
    void record_if_changed (size_t i, dsp::ProcessorParameter * param)
    {
      assert (i < prev_values_.size ());
      float modulated = param->currentValue ();
      if (
        !utils::math::floats_equal (prev_values_[i].modulated_value, modulated))
        {
          changes_.push_back (
            { i, param->baseValue (), param->valueAfterAutomationApplied (),
              modulated, param });
          prev_values_[i].modulated_value = modulated;
        }
    }

    /** Clears the change list after custom_process_block() returns. */
    void clear () { changes_.clear (); }
  };

private:
  struct BaseProcessingCache
  {
    units::sample_rate_t sample_rate_;
    units::sample_u32_t  max_block_length_{};

    /**
     * @brief True while inside process_block(), false otherwise.
     *
     * Used to enforce that change_tracker_ is only accessed during
     * custom_process_block(). Set at the start of process_block() and
     * cleared before returning.
     */
    bool is_processing_ = false;
  };

public:
  ProcessorBase (
    utils::IObjectRegistry &registry,
    utils::Utf8String       name = { u8"ProcessorBase" },
    QObject *               parent = nullptr);

  ~ProcessorBase () override;

  /**
   * @brief Set a custom name to be used in the DSP graph.
   *
   * Port designation providers read the name at call time, so owned ports
   * pick up the new name automatically.
   */
  void set_name (const utils::Utf8String &name);

  /**
   * @brief Adds an input port and installs the default designation provider
   * ("<processor name>/<port label>").
   *
   * Set any custom designation provider after adding the port, or it will be
   * overwritten by the default.
   */
  void add_input_port (const dsp::PortUuidReference &uuid);
  /**
   * @brief Adds an output port and installs the default designation provider
   * ("<processor name>/<port label>").
   *
   * Set any custom designation provider after adding the port, or it will be
   * overwritten by the default.
   */
  void add_output_port (const dsp::PortUuidReference &uuid);
  void add_parameter (const dsp::ProcessorParameterUuidReference &uuid);

  /**
   * @brief Emitted after a parameter was added.
   *
   * Not emitted for parameters restored from JSON (their objects are not
   * resolvable at that point); callers needing to observe all parameters
   * must handle restoration separately.
   */
  Q_SIGNAL void parameterAdded (dsp::ProcessorParameter * param);

  /**
   * @brief All ports of the processor, including detached ones, in bus order.
   *
   * The authoritative port lists: position within them is the bus index used
   * to match ports against bus configurations during reconciliation, and the
   * lists are serialized as-is. Processing/graph consumers should use
   * get_attached_input_ports() / get_attached_output_ports() instead.
   */
  auto &get_all_input_ports () const { return input_ports_; }
  auto &get_all_output_ports () const { return output_ports_; }

  /** UUIDs of all input and output ports. */
  std::unordered_set<dsp::PortUuid> get_all_port_ids () const;

  /**
   * @brief View of the attached subset of the port lists (detached ports
   * excluded).
   *
   * Derived on read; this is what processing and graph code should consume.
   */
  auto get_attached_input_ports () const
  {
    return input_ports_ | std::views::filter (attached_only);
  }
  auto get_attached_output_ports () const
  {
    return output_ports_ | std::views::filter (attached_only);
  }

  /**
   * @brief All audio ports of the processor for @p flow, including detached
   * ones, in bus order.
   */
  std::vector<AudioPort *> get_all_audio_ports (PortFlow flow) const
  {
    return audio_ports_of (
      flow == PortFlow::Input
        ? std::views::all (input_ports_)
        : std::views::all (output_ports_));
  }

  /**
   * @brief The attached audio ports of the processor for @p flow, in bus
   * order (see get_attached_input_ports()).
   */
  std::vector<AudioPort *> get_attached_audio_ports (PortFlow flow) const
  {
    return audio_ports_of (
      flow == PortFlow::Input
        ? get_attached_input_ports ()
        : get_attached_output_ports ());
  }

  auto &get_parameters () const { return params_; }

  /**
   * @brief Returns the change tracker.
   *
   * Only valid to call during custom_process_block() (while is_processing_
   * is true).
   */
  const ParameterChangeTracker &change_tracker () const noexcept
  {
    assert (processing_caches_ && processing_caches_->is_processing_);
    return change_tracker_;
  }

  /**
   * @brief Switches the processor into or out of offline rendering
   * mode.
   *
   * Offline rendering processes the same blocks without a realtime
   * deadline, so processors may trade latency for determinism (for
   * example, running scheduled background work inline). Implementations
   * must keep realtime processing safe when offline mode is off.
   *
   * @param offline True during offline rendering. Must be toggled
   * while processing is stopped.
   */
  virtual void set_offline_mode (bool offline) noexcept { }

  // ============================================================================
  // IProcessable Interface
  // ============================================================================

  utils::Utf8String get_node_name () const final { return name_; }

  /**
   * @brief A view of the node name, for contexts that must not allocate.
   */
  std::string_view node_name_view () const noexcept [[clang::nonblocking]]
  {
    return name_.view ();
  }

  /**
   * @brief Calls custom_process_block() internally after processing all the
   * parameters.
   *
   * This is done this way to make sure all parameters are processed by the
   * owning processor as intended and to avoid mistakes by leaving it up to
   * processor implementations to do.
   */
  void process_block (
    const graph::NodeWiring     &wiring,
    dsp::graph::ProcessBlockInfo time_nfo,
    const dsp::ITransport       &transport,
    const dsp::TempoMap         &tempo_map) noexcept final;
  void prepare_for_processing_impl (
    units::sample_rate_t sample_rate,
    units::sample_u32_t  max_block_length) final;
  void
  complete_wiring (graph::NodeWiring &wiring, const graph::Graph &graph) final;
  void release_resources () final;

  // ============================================================================

protected:
  /**
   * @brief Custom processor logic after processing all owned parameters.
   *
   * By default, this does passthrough to same-type ports.
   */
  virtual void custom_process_block (
    const graph::NodeWiring     &wiring,
    dsp::graph::ProcessBlockInfo time_nfo,
    const dsp::ITransport       &transport,
    const dsp::TempoMap         &tempo_map) noexcept [[clang::nonblocking]];

  virtual void custom_prepare_for_processing (
    units::sample_rate_t sample_rate,
    units::sample_u32_t  max_block_length)
  {
  }

  virtual void custom_release_resources () { }

public:
  /** @brief The registry this processor and its ports live in. */
  auto registry () const -> utils::IObjectRegistry & { return registry_; }

private:
  static constexpr auto kProcessorNameKey = "processorName"sv;
  static constexpr auto kInputPortsKey = "inputPorts"sv;
  static constexpr auto kOutputPortsKey = "outputPorts"sv;
  static constexpr auto kParametersKey = "parameters"sv;
  friend void           to_json (nlohmann::json &j, const ProcessorBase &p);
  friend void           from_json (const nlohmann::json &j, ProcessorBase &p);

  static constexpr auto attached_only = [] (const auto &port_ref) {
    return !port_ref.get ()->detached ();
  };

  /**
   * @brief Transforms a port-reference view into the AudioPort pointers it
   * holds.
   *
   * The port lists are heterogeneous (MIDI/CV ports included); non-audio
   * ports are filtered out here.
   */
  static std::vector<AudioPort *> audio_ports_of (auto refs_view)
  {
    return refs_view | std::views::transform (&dsp::PortUuidReference::get)
           | utils::views::qobject_cast_and_filter<AudioPort>
           | std::ranges::to<std::vector> ();
  }

  /**
   * @brief The designation provider given to owned ports, producing
   * "<processor name>/<port label>".
   *
   * Reads the processor's current name at call time.
   */
  Port::FullDesignationProvider designation_provider_for_ports () const;

private:
  utils::IObjectRegistry &registry_;
  utils::Utf8String       name_;

  /** All ports, including detached ones, in bus order (see
   * get_all_input_ports()). */
  std::vector<dsp::PortUuidReference>               input_ports_;
  std::vector<dsp::PortUuidReference>               output_ports_;
  std::vector<dsp::ProcessorParameterUuidReference> params_;

  // Caches
  std::unique_ptr<BaseProcessingCache> processing_caches_;

  /**
   * Parameter change tracking state.
   *
   * Kept outside processing_caches_, which is released and recreated with
   * each preparation: the tracked values last until prepare() reseeds them
   * for a new wiring.
   */
  ParameterChangeTracker change_tracker_;

  BOOST_DESCRIBE_CLASS (
    ProcessorBase,
    (utils::UuidIdentifiableObject),
    (),
    (),
    (name_))
};

/**
 * @brief Helper class to insert nodes and connections pertaining to a
 * ProcessorBase instance to a graph.
 *
 * Since all processors use a common interface to get their input & output
 * ports, this removes the need to have custom per-processor logic, hence this
 * class is used.
 */
class ProcessorGraphBuilder
{
public:
  static void add_nodes (dsp::graph::Graph &graph, ProcessorBase &processor);
  static void
  add_connections (dsp::graph::Graph &graph, ProcessorBase &processor);
};

} // namespace zrythm::dsp

DEFINE_UUID_HASH_SPECIALIZATION (zrythm::dsp::ProcessorBase::Uuid)
