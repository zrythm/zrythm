---
version: alpha
name: Zrythm
description: Dark-first design system for the Zrythm DAW (Qt Quick/QML)
colors:
  primary: "#FFAE00"
  secondary: "#323232"
  surface: "#161616"
  background: "#000000"
  on-surface: "#E3E3E3"
  alternate-surface: "#0F0F0F"
  record: "#D90368"
  solo-green: "#009B86"
  success: "#009B86"
  warning: "#FFD100"
  error: "#FF4747"
  notification-surface-info: "#292929"
  notification-surface-success: "#003229"
  notification-surface-warning: "#332800"
  notification-surface-error: "#421C19"
  superorange: "#FF5500"
  spring-green: "#40FFA0"
  jonquil-yellow: "#FFD100"
  munsell-red: "#FF0040"
  electric-purple: "#A654F7"
  gunmetal: "#2E3138"
  placeholder: "#FFFFFF80"
  shadow: "#000000B3"
  overlay-standout: "#FFFFFF40"
  overlay-hover: "#FFFFFF1A"
typography:
  button:
    fontFamily: Zrythm Sans
    fontSize: 12px
    fontWeight: 700
  semibold:
    fontFamily: Zrythm Sans
    fontSize: 12px
    fontWeight: 500
  body:
    fontFamily: Zrythm Sans
    fontSize: 12px
    fontWeight: 400
  track-name:
    fontFamily: Zrythm Sans
    fontSize: 12px
    fontWeight: 500
  channel-state:
    fontFamily: Zrythm Sans
    fontSize: 9px
    fontWeight: 700
  faded:
    fontFamily: Zrythm Sans
    fontSize: 11px
    fontWeight: 400
  arranger:
    fontFamily: Zrythm Sans
    fontSize: 11px
    fontWeight: 500
  arranger-bold:
    fontFamily: Zrythm Sans
    fontSize: 11px
    fontWeight: 700
  small:
    fontFamily: Zrythm Sans
    fontSize: 10px
    fontWeight: 400
  x-small:
    fontFamily: Zrythm Sans
    fontSize: 9px
    fontWeight: 400
  xx-small:
    fontFamily: Zrythm Sans
    fontSize: 8px
    fontWeight: 400
rounded:
  sm: 4px
  md: 6px
  lg: 9px
  full: 12px
spacing:
  base: 4px
  control-height: 24px
  compact-control-height: 18px
  dropdown-icon-size: 16px
  floating-surface-width: 360px
components:
  button:
    backgroundColor: "{colors.secondary}"
    textColor: "{colors.on-surface}"
    typography: "{typography.button}"
    rounded: "{rounded.lg}"
    height: 24px
    padding: 6px
  button-hover:
    backgroundColor: "#414141"
  button-pressed:
    backgroundColor: "#262626"
  button-toggled:
    backgroundColor: "{colors.primary}"
    textColor: "{colors.surface}"
  button-emphasized:
    backgroundColor: "{colors.on-surface}"
    textColor: "{colors.surface}"
  button-destructive-toggled:
    backgroundColor: "{colors.error}"
    textColor: "{colors.surface}"
  combo:
    backgroundColor: "{colors.secondary}"
    textColor: "{colors.on-surface}"
    typography: "{typography.button}"
    rounded: "{rounded.lg}"
    height: 24px
    width: 140px
  input:
    backgroundColor: "{colors.secondary}"
    textColor: "{colors.on-surface}"
    typography: "{typography.body}"
    rounded: "{rounded.sm}"
    height: 24px
    width: 200px
    padding: 4px
  checkbox:
    backgroundColor: "{colors.secondary}"
    rounded: "{rounded.sm}"
    size: 16px
  checkbox-checked:
    backgroundColor: "{colors.primary}"
  slider:
    backgroundColor: "{colors.on-surface}"
    fill-color: "{colors.primary}"
    handle-color: "{colors.primary}"
    handle-size: 18px
    height: 24px
    width: 200px
  tab:
    backgroundColor: "{colors.secondary}"
    textColor: "{colors.on-surface}"
    typography: "{typography.semibold}"
    rounded: "{rounded.full}"
    height: 24px
  tab-selected:
    backgroundColor: "{colors.primary}"
    textColor: "{colors.surface}"
  menu-item:
    textColor: "{colors.on-surface}"
    typography: "{typography.semibold}"
    rounded: "{rounded.sm}"
    height: 24px
    padding: 8px
  menu-item-highlighted:
    backgroundColor: "{colors.primary}"
    textColor: "{colors.surface}"
  list-item:
    textColor: "{colors.on-surface}"
    typography: "{typography.semibold}"
    rounded: "{rounded.sm}"
    height: 24px
    padding: 6px
  list-item-selected:
    backgroundColor: "{colors.primary}"
    textColor: "{colors.surface}"
  popup:
    backgroundColor: "{colors.secondary}"
    textColor: "{colors.on-surface}"
    rounded: "{rounded.sm}"
    padding: 4px
  dialog:
    backgroundColor: "{colors.surface}"
    padding: 12px
  alert-dialog:
    width: "{spacing.floating-surface-width}"
  toast:
    width: "{spacing.floating-surface-width}"
    padding: 12px
elevation:
  raised:
    offset: 2px
    blur: 0.6
    color: "#000000B3"
---

<!---
SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
SPDX-License-Identifier: FSFAP
-->

# Zrythm UI Design Specification

Design specification for the Zrythm QML user interface. This document is the
single source of truth for the design system. The design is dark-first; the
light theme follows the same rules with mirrored token values. The YAML front
matter carries the machine-readable dark-mode tokens; the markdown body is
the human-readable specification.

Scope note: this document records tokens, reusable conventions, and
accessibility contracts. Per-component realization arithmetic — padding
sums, inset offsets, one-off geometry no other surface reuses — lives in
the components' code; canonical proportions more than one surface shares
(control heights, floating-surface widths) are tokens and stay here.
Views and screens are specified by their layout rules and the shared
components they reuse, not by per-view geometry.

## Overview

1. **Dark-first** — near-black surfaces (`#000000`–`#161616`) for extended studio
   sessions; a full light theme is derived from the same tokens.
2. **Single accent** — one brand accent (Zrythm orange `#FFAE00` in dark mode,
   celestial blue `#009DFF` in light mode) drives selection, focus, toggled
   states, links and progress.
3. **High-contrast accents** — the accent stands out clearly against dark
   surfaces for selection and playhead indicators.
4. **Compact density** — 24 px control height, 8–14 px type scale, 4 px padding:
   professional audio-tool conventions.
5. **Semantic color roles** — solo (green), record (pink), failure and
   destructive actions (red) — map directly to DAW interaction patterns.
6. **Derived states, not new colors** — hover/press/focus colors are computed
   from base tokens by fixed rules (see [State derivation rules](#state-derivation-rules)), so
   every control shifts consistently.
7. **One typeface, many roles** — a single variable font family keeps the UI
   unified while weights and sizes create hierarchy.

## Colors

### Core tokens

Colors are defined as named tokens. Hex values below are exact; modes that
share a value show it once.

| Token | Dark | Light | Role |
|---|---|---|---|
| `accentToken` | `zrythm-orange` | — | The accent as a token; `primaryColor` derives from it |
| `primaryColor` | `#FFAE00` | `#009DFF` | Accent: selection, focus, checked/toggled fills. The color of `accentToken` in the mode |
| `zrythmColor` | `#FFAE00` | — | Default dark accent (Zrythm orange) |
| `celestialBlueColor` | `#009DFF` | — | Default light accent fallback |
| `recordColor` | `#D90368` | `#9E004A` | Recording workflow (record buttons, armed states, playhead while recording) |
| `soloGreenColor` | `#009B86` | `#006456` | Solo state |
| `successColor` | `#009B86` | `#006456` | Positive confirmations (export finished, project saved) |
| `warningColor` | `#FFD100` | `#675300` | Recoverable problems (device fallback, refused operation) |
| `errorColor` | `#FF4747` | `#A30015` | Failures (plugin crashed, export failed), destructive actions (delete, Don't Save), and over-level metering |
| `pageColor` | `#161616` | `#E3E3E3` | Window/panel background |
| `backgroundColor` | `#000000` | `#FFFFFF` | Deepest background layer |
| `alternateBackgroundColor` | `#0F0F0F` | `#D9D9D9` | Alternating row backgrounds (palette `alternateBase`) — the page color recessed by the same perceptual step (≈ 3.7 L*) in both modes |
| `cardColor` | `#212121` | `#EDEDED` | Card surfaces (grouped rows) — the page color raised by the same perceptual step (≈ 3.7 L*) in both modes |
| `buttonBackgroundColor` | `#323232` | `#CDCDCD` | Control surfaces (buttons, combos, popups) |
| `textColor` | `#E3E3E3` | `#161616` | Primary text; also the *fill* of emphasized buttons (via the `dark` palette role) |
| `placeholderTextColor` | white @ 50 % | black @ 50 % | Text field placeholder |
| `shadowColor` | black @ 70 % | — | Drop shadows |
| `backgroundAppendColor` | white @ 25 % | black @ 25 % | Overlay to make things stand out (menu-bar hover, popup borders) |
| `buttonHoverBackgroundAppendColor` | white @ 10 % | black @ 10 % | Flat (toolbar) button hover overlay |

The theme holds the accent as `accentToken`. `primaryColor` is the color of
the token when the token is usable in the mode, and otherwise the default
accent of the mode: dark-only accents (`zrythmColor`, `jonquilYellowColor`,
`springGreen`, `munsellRed`) resolve to `celestialBlueColor` in light mode, and
the light-only `gunmetalColor` resolves to `zrythmColor` in dark mode. An
unknown token resolves to the default accent of the mode. A component sets
the accent through the token.

`recordColor`, `soloGreenColor`, and the severity colors (`successColor`,
`warningColor`, `errorColor`) are exempt from this fallback: their hues —
and therefore their meaning — are fixed across modes. Their light values
derive mechanically from the dark ones — same OKLCH hue, maximum in-gamut
chroma at a fixed OKLCH lightness of 0.45.
Value collisions with other tokens (`successColor` = `soloGreenColor` in
both modes, `warningColor` = `jonquilYellowColor` in dark mode) are
deliberate; the tokens are semantically independent and may diverge.

Text and meaningful glyphs reach ≥4.5:1 against the surface beneath;
indicator fills, bars, and lines — non-text elements — reach 3:1.
When a mode-exempt hue (`recordColor`, `soloGreenColor`, the severity
colors) misses that as resting text or glyphs, keep its OKLCH hue and
chroma (within gamut) and shift the lightness away from the surface
until it passes; fills keep the base value and take polarity text
([Buttons](#buttons)).

### Secondary accent colors

| Token | Hex | Availability |
|---|---|---|
| `superorangeColor` | `#FF5500` | both |
| `springGreen` | `#40FFA0` | dark only |
| `jonquilYellowColor` | `#FFD100` | dark only |
| `munsellRed` | `#FF0040` | dark only |
| `electricPurple` | `#A654F7` | both |
| `gunmetalColor` | `#2E3138` | light only |

`superorangeColor` is a high-intensity accent for strongly active
states; the rest are alternate accent choices.

### Track colors

Tracks carry an optional user-set color. Unset tracks draw a default
derived from their type; stored colors persist in projects and the
`color` key is omitted from project JSON while unset. The derivation
lives in the C++ `TrackColorTable` singleton (`gui/qquick/track_colors.h`);
the QML `TrackColors` singleton resolves the effective color reactively,
so color changes refresh the UI. `tst_TrackColors.qml` pins the
resulting hexes.

The default of a track type is its hue in the table below, rendered in
OKLCH at lightness 0.70 and chroma 0.25. Hues sit at least 20° apart so
adjacent types stay distinguishable in the track list, the mixer and
the picker.

| Type | Hue |
|---|---|
| Master | 0° |
| MIDI group | 40° |
| Instrument | 60° |
| MIDI | 80° |
| MIDI bus | 100° |
| Audio | 130° |
| Audio bus | 155° |
| Audio group | 180° |
| Folder | 210° |
| Chord | 250° |
| Marker | 320° |

Light-mode variants keep the hue and chroma and lower the lightness in
0.02 steps until the color reaches 3:1 against the light page color
(`lightPageColor`, `#E3E3E3`), with a lightness floor of 0.45.

### State derivation rules

State colors derive programmatically from the base fill:

| State | Fill rule | Border | Content |
|---|---|---|---|
| Default | base token | none (see per-component) | `textColor` |
| Hovered / visual focus | blend toward contrast × 1.3 — dark colors get **lighter**, light colors get **darker** | none | unchanged |
| Pressed (down) | stronger × 1.3 — dark colors get **darker**, light colors get **lighter** | 2 px `highlight` (accent) where the component draws a focus border | text also strengthened |
| Toggled / checked | `accent` fill | none | polarity text against the fill |
| Disabled | unchanged | unchanged | 70 % opacity |
| Window inactive | unchanged | unchanged | 85 % opacity (60 % if also disabled) |

Example (dark mode button `#323232`): hover ≈ `#414141`, pressed ≈ `#262626`.

Keyboard focus is additionally signalled by a **2 px accent border** on
buttons, combos, tabs, checkboxes, text fields and toolbuttons; at rest,
bordered controls (text fields, checkboxes) use a 1 px `mid` border.

All color and border-width changes animate over **200 ms** with
`Easing.OutExpo` easing.

### Qt palette roles

The tokens map onto the Qt Quick Controls palette roles. Dark-mode values
shown; `blend` means "button background blended toward contrast × 1.3"
(≈ `#414141`).

| Role | Value (dark) | Used for |
|---|---|---|
| `window` / `windowText` | `#161616` / `#E3E3E3` | Page background, label text |
| `button` / `buttonText` | `#323232` / `#E3E3E3` | Control surfaces and their text |
| `base` | `#323232` | Text-editor controls and item views |
| `alternateBase` | `#0F0F0F` | Alternating row backgrounds |
| `light`, `mid`, `midlight` | blend (≈ `#414141`) | Combo hover (`light`), unfocused 1 px borders (`mid`) |
| `dark` | `#E3E3E3` | Emphasized ("Important") button fill |
| `brightText` | `#161616` | Text on accent/highlight fills |
| `highlight` / `highlightedText` | `#FFAE00` / `#161616` | Selection fills and their text |
| `link` / `linkVisited` | `#FFAE00` / `#DBBB8F` | Hyperlinks (derived — see [Hyperlinks](#hyperlinks)) |
| `placeholderText` | white @ 50 % | Placeholder text |
| `shadow` | black @ 70 % | Shadows |
| `toolTipBase` / `toolTipText` | `#323232` / `#E3E3E3` | Tooltips |

## Typography

* **Family:** Zrythm Sans, the bundled Noto Sans variable font under a
  Zrythm-only family name. The app loads every bundled font at startup and
  registers the bundled Arabic, Hebrew, Korean, Simplified/Traditional
  Chinese, Thai, and Symbols fonts as the fallbacks of their scripts
  (`set_up_bundled_fonts()` in `src/frontends/gui/backend/bundled_fonts.h`).
  The Symbols fonts also follow the fonts of every script.
  Characters that no bundled font has come from a system font.
* **Base size:** 10 pt (`fontPointSize`); text roles are defined in pixels.
* **Line height:** automatic (font default); text roles do not override it.

| Token | Size | Weight | Used for |
|---|---|---|---|
| `buttonTextFont` | 12 px | Bold | Buttons, combos, toolbuttons |
| `semiBoldTextFont` | 12 px | Medium (500) | Tabs, menu-bar labels, menu items, checkboxes, list rows |
| `normalTextFont` | 12 px | Normal (400) | Labels, text fields, tooltips |
| `trackNameTextFont` | 12 px | Medium (500) | Track headers in the arrangement view |
| `channelStateTextFont` | 9 px | Bold | Channel state button glyphs (letters and the record dot) |
| `fadedTextFont` | 11 px | Normal | Secondary/disabled text |
| `arrangerObjectTextFont` | 11 px | Medium | Text inside arranger objects |
| `arrangerObjectBoldTextFont` | 11 px | Bold | Emphasized arranger object text |
| `smallTextFont` | 10 px | Normal | Auxiliary info, timestamps |
| `xSmallTextFont` | 9 px | Normal | Fine print, note labels |
| `xxSmallTextFont` | 8 px | Normal | Dense editor annotations |

## Layout & Spacing

Spacing uses a **4 px base unit**: paddings, gaps, and offsets are multiples
of it (4, 8, 12, 16, 24), and the standard control height is 24 px (6 units).

| Token | Value | Purpose |
|---|---|---|
| `buttonHeight` | 24 px | Standard control height (buttons, combos, text fields, menu/list rows) |
| `compactControlHeight` | 18 px | Dense inline controls: channel state chips, compact word-mode selectors (see [Channel state buttons](#channel-state-buttons)) |
| `buttonPadding` | 4 px | Default control padding and spacing |
| `animationDuration` / easing | 200 ms, `OutExpo` | Color/border transitions, popup enter |
| `toolTipDelay` | 700 ms | Hover dwell before tooltip shows |
| `disabledOpacityFactor` / `inactiveOpacityFactor` | 0.7 / 0.85 | See [State derivation rules](#state-derivation-rules) |

When the platform requests reduced motion, slide and move animations are
skipped in favor of instant changes or simple fades; continuous
functional animations, such as an indeterminate progress bar, keep
running.

## Elevation

Depth comes from a single shadow level plus surface/border contrast:

| Level | Shadow | Applied to |
|---|---|---|
| Flat | none | Panels, lists, fields, tabs and every button in every state |
| Raised | 2 px offset (both axes), blur 0.6, black @ 70 % (`shadowColor`) | Popup surfaces: toasts, tooltips, menus, combo popups |

## Shapes

The shape language is soft-rounded, never sharp. Corner radii come from a
three-step scale, with fully-round pill ends for tab bars:

| Token | Radius | Used for |
|---|---|---|
| `rounded.sm` (`textFieldRadius`) | 4 px | Text fields, checkboxes, popup surfaces |
| `rounded.md` (`toolButtonRadius`) | 6 px | Toolbar buttons |
| `rounded.lg` (`buttonRadius`) | 9 px | Buttons, combos |
| `rounded.full` | 12 px (half the 24 px control height) | Pill ends: first/last tab outer corners |

Tab bars read as a single pill: only the outer corners of the first and last
tabs are rounded. Progress bar radii are half the bar height.

## Components

State tables use the derivation rules from [State derivation rules](#state-derivation-rules);
only deviations are spelled out. Dark-mode values shown.

### Buttons

Rounded (radius 9), 24 px tall, bold 12 px label with a 6 px horizontal
text inset, flat in every state.

| Variant / state | Fill | Text |
|---|---|---|
| Default | `#323232` | `#E3E3E3` |
| Hovered | ≈ `#414141` | unchanged |
| Pressed | ≈ `#262626` + 2 px accent border | strengthened |
| Keyboard focus | ≈ `#414141` + 2 px accent border | unchanged |
| Toggled (checked) | accent `#FFAE00` | `#161616` — the fill-text polarity against the accent |
| **Emphasized** (`highlighted`) | near-white `#E3E3E3` (`dark` role) | dark `#161616` |
| **Destructive** | base button fill at rest, error fill when toggled | adjusted error hue at rest, polarity text when toggled |

Fill text is white or `#161616` — whichever reaches ≥4.5:1 against the
fill.

### Drop Down (ComboBox)

Button-styled closure (radius 9, 140 × 24, bold 12 px) with a 16 px
chevrons-up-down glyph in `textColor`, inset 10 px from the trailing edge.

| State | Appearance |
|---|---|
| Default | button fill `#323232` |
| Hovered | lightened fill |
| Pressed | strengthened fill + 2 px accent border |
| Keyboard focus | 2 px accent border |
| Editable | inset text field matching [Text fields](#text-fields): `base` fill, radius 4, 1 px `mid` border → 2 px accent when focused |

The popup is a `base`-style surface (see
[Tooltips and popups](#tooltips-and-popups)) with 4 px content padding,
kept 4 px from the window edges, that slides in from half its height
while fading in (200 ms, `OutExpo`) and fades out. Items follow the
shared item spec (radius 4, 6 px text pad — see [Lists](#lists)); the
**current item is marked
with a check glyph at its trailing edge** in `textColor`, while hover and
keyboard highlight use the accent fill.

### Hyperlinks

Hyperlinks use the palette `link` color, derived from the accent in
both modes: the accent itself where it passes 4.5:1 as text on the page
(`#FFAE00` in dark mode), otherwise the accent hue at the severity-token
lightness (OKLCH L 0.45, maximum in-gamut chroma — `#005894` in light
mode). Visited links keep the link's hue and lightness and reduce the
chroma to 40 % — a mechanical fade that preserves contrast on every
surface for every accent. Inline links render underlined; button-like
link affordances (the toast action) do not. Selection, focus, and
toggled fills keep the full-strength accent in both modes. Links render
on page surfaces.

### Tabs

The bar reads as one pill: the
first and last tabs round their outer corners at half the height. Labels use
`semiBoldTextFont`.

| State | Fill | Text |
|---|---|---|
| Default | `#323232` | `#E3E3E3` |
| Hovered (unselected) | ≈ `#414141` | unchanged |
| Pressed | strengthened | unchanged |
| Keyboard focus | base + 2 px accent border | unchanged |
| Selected (checked) | accent `#FFAE00` | dark `#161616` |

Tabs activate on drag-hover after a short dwell (drag-to-switch-tab).

### Tooltips and popups

The shared popup surface: `button` fill `#323232`,
radius 4, 1 px `backgroundAppendColor` (white @ 25 %) border, drop shadow.
Used by tooltips and combo/menu popups. Content (menu and combo items) sits
on 4 px padding inside the surface.

Tooltips: 12 px text in `toolTipText`, 4 px padding, 700 ms
delay, placed 3 px above the control (below if it does not fit).

### Color picker

The shared color picker popover (`ColorPickerPopover`) is a grid of
24 px cells with 4 px spacing: a default cell, up to thirteen swatch
cells, and a custom cell. Callers supply the current color state, the
color the default cell previews, and handle the `colorSelected` /
`unsetRequested` signals.

The default cell previews the subject's default color with a diagonal
slash in the cell's polarity ink; selecting it requests the unset
state. Swatch cells carry the picker palette (the canonical track-type
defaults in the current mode); the custom cell shows a four-quadrant
preview and opens the system color dialog.

The selected cell takes a 2 px border in its own polarity ink, keeps
keyboard focus when the popover opens, and shows the standard focus
ring outside the cell; hover and press follow the state derivation
rules. Every cell is a radio button to assistive technology (the
custom cell a push button); arrow keys traverse the grid and Return,
Enter and Space activate.

Picking a swatch equal to the subject's current default resets to the
default rather than storing the mode-specific value as an explicit
color.

### Dialogs

Dialogs open as native windows: the OS provides the title bar, frame and
shadow, and the dialog paints a flat surface-colored client area inside
that frame. Alerts fill that client area with the layout below. Content
padding is 12 px on the spacing grid; standard dialogs carry their title
in the OS title bar and the client area does not repeat it — alerts are
the exception, their heading and window title mirror each other.

**Alerts** — confirmations and the notification Interruption tier —
show a 16 px severity glyph in the full-strength severity token at the
leading edge of a `semiBoldTextFont` heading with the message in
`normalTextFont` spanning the full content width beneath the glyph.
Alerts are 360 px wide.

**Buttons** fill the row: each takes an equal share (8 px apart), never
less than its own label; the arrangement mirrors in RTL: accept in the
trailing slot, cancel next to it, further actions leading. The accept
button is the dialog's default — Return and Enter activate it from
anywhere in the dialog — and renders in the Emphasized variant. Reject
and destructive actions never take the default: when the accept action
is destructive, the dialog has no default and keeps focus off the
button row — Return activates nothing and Escape still cancels; a
dialog without a cancel dismisses, activating no button. Initial
focus goes to the first text-entry field if present, else the default
button; dialogs take focus on appearance. While a modal dialog is open, the
parent window paints a black @ 35 % scrim that fades in with the
standard transition.

### Progress bar

6 px tall track in `textColor` and an accent fill, both with radius set to
half the bar height. The indeterminate state scrolls five accent
blocks of width/3 in a 1500 ms `InOutQuad` loop.

### Slider

24 px tall control (200 px implicit width) with an 18 px round handle; the
track reuses the progress-bar anatomy — a 6 px groove in `textColor` and an
accent fill, both at radius 3. The handle takes the accent itself — the
checked-state fill — with a 1 px polarity-ink edge (`polarityTextColor` of the
accent) so it stays defined against the light groove it rides on; the
ink-on-accent rule is the checked checkbox glyph's.

| State | Handle |
|---|---|
| Default | accent fill + 1 px polarity-ink edge |
| Hovered | fill blended toward contrast |
| Pressed | fill strengthened |
| Keyboard focus | 2 px accent border, fill blended toward contrast |
| Disabled / window inactive | unchanged (shared opacity rules) |

Hover and press follow the shared derivation rules. The handle follows the
checkbox-indicator pattern: a press strengthens the fill without adding a
border, and only keyboard focus raises the 2 px accent border.

Vertical sliders mirror the geometry and fill from the bottom edge (fader
convention): the minimum rests at the bottom and the handle travels up.
Mirrored horizontal (RTL) sliders fill from the trailing edge.

### Selectable text

Headings and labels use `normalTextFont` in `windowText`. Text selection uses
`selectionColor` = accent and `selectedTextColor` = page color (orange
highlight, dark selected text).

### Checkbox

16 × 16 rounded-square
(radius 4) indicator, `semiBoldTextFont` label, 6 px spacing.

| State | Indicator |
|---|---|
| Unchecked | `base` fill + 1 px `mid` border |
| Hovered | fill blended toward contrast |
| Pressed | strengthened fill |
| Keyboard focus | 2 px accent border |
| Checked | accent `#FFAE00` fill + 12 px dark check glyph |

### Text fields

`base` fill, radius 4, 24 px tall, 200 px
implicit width, `normalTextFont`.

| State | Border | Text |
|---|---|---|
| Default | 1 px `mid` | `textColor` |
| Focused | 2 px accent | `textColor`, selection = accent / page color |
| Invalid | 2 px `errorColor` | `textColor` |
| Placeholder | 1 px `mid` | 50 % white |

### Menu bar

Transparent items, 12 px Medium (`semiBoldTextFont`) label in the
`buttonText` color role, 12 px left / 16 px right padding, 24 px tall.

| State | Fill |
|---|---|
| Default | transparent |
| Hovered | `backgroundAppendColor` overlay (white @ 25 %) |
| Open (down) | accent `#FFAE00` |

### Toolbar buttons

Flat 24 × 24 (radius 6) icon buttons with
16 px icons, bold 12 px labels.

| State | Appearance |
|---|---|
| Default | transparent |
| Hovered / pressed | `buttonHoverBackgroundAppendColor` overlay (white @ 10 %) |
| Keyboard focus | 2 px accent border |
| Toggled (checked) | accent-colored icon and text (no fill) |

### Menu buttons

A toolbar button that opens a menu of choices instead of acting
immediately. The label is a noun naming what the menu contains
("Filters", "Presets", "Functions"); action verbs are reserved for
controls that act immediately. The trailing 12 px chevron-down glyph in
`textColor` — the same dropdown cue as the combo box — signals the
popup. An optional 16 px leading icon may aid recognition. While state
controlled by the menu is in effect (e.g. filters applied), label and
chevron take the accent color per the toolbar button toggled rule;
command menus never appear toggled. The tooltip names the outcome
("Filter the plugin list").

### Channel state buttons

Dense checkable chips for channel and signal states on track headers
and mixer strips: 18 × 18, radius 4, a single bold 9 px glyph
(`channelStateTextFont`) — letters for states (M, S, L, Ø), a 10 px `●`
for record — always with a tooltip. Related chips group into pills
(horizontal in track headers and mixer strips) whose shared
corners are flattened, rounding only the pill's outer corners. These
chips are flat, like every button.

| Chip | Rest | Checked |
|---|---|---|
| Solo (S) | button fill | `soloGreenColor` + polarity ink |
| Record (●) | button fill, glyph in `recordTextColor` (the record hue at 4.5:1) | `recordColor` + polarity ink |
| Mute (M), Listen (L) | button fill | emphasized inversion (`textColor` fill + polarity ink) |
| Mono, phase (Ø), monitor | ghost (below) | emphasized inversion |

Ghost chips — the secondary pills (mono, phase, monitor) and standalone
actions such as channel settings — are transparent at rest with
`windowText` @ 62 % ink and the toolbar-button hover overlay. When any
chip in a ghost pill is checked, the whole pill materializes: every chip
takes the button fill and the checked chip shows its inversion fill.
The monitor chip cycles Off → On → Auto on click; On and Auto render
checked, and Auto additionally shows a 5 px accent dot in the top
trailing corner.

Compact word-mode selectors at the same density (e.g. the automation
lane's On/Touch/Off group) share the chip geometry — 18 px tall, radius
4, `channelStateTextFont`, flat linked pills — with the selected mode
taking the accent, since they select a mode rather than latch a state.

### Expanders

Expandable sections (`ExpanderBox`) fold a titled body under a header
row of icon, title and chevron; the header toggles the fold and can
carry an optional trailing action. The compact density — borderless,
no frame padding, a `compactControlHeight` header — serves dense
surfaces such as mixer strips and inspector sections; the standard
density frames and pads the body. A host can drive the fold state from
outside so that one toggle folds a level across many expanders at once.

### Mixer

Channel strips sit side by side at a uniform fixed width in a
horizontally scrollable row, the master strip pinned at the trailing
edge. Strips sit on the page color and follow the shared
selection/hover derivation rules. Section state is shared by every
strip: folding a level folds it in all channels, and each section body
takes the height of the tallest content among strips, so headers,
faders and lower rows line up exactly. All content stays visible —
nothing scrolls inside a strip — and plugin groups always show one
trailing empty slot as a drop target. Top to bottom, a strip carries:

- **Header** — a full-width track-color bar above the track icon and
  name (elided); the name takes the selection's bold font and the
  header dims while the channel is muted.
- **Sections** — MIDI FX, Inserts and Sends as compact-density
  [Expanders](#expanders). A level a channel does not carry (MIDI FX
  on audio channels, Sends on the master strip) is hidden with its
  height reserved as blank space, keeping the strips below aligned; a
  level no strip carries disappears everywhere.
- **Balance** — the shared balance control: a center-detent knob
  between `L`/`R` labels with the position as text (`C`, `L50`,
  `R50`).
- **Fader and meters** — the fader carries dB ticks with unity in the
  accent; the amplitude range tops at 2.0, so +6 dB is the top stop,
  and tick positions come from the parameter's fader-curve inverse,
  landing exactly where the cap reads. Fader and meter dB legends hide
  when the fader runs too short for the legend rows. Channel meters
  are continuous gradient bars in the shared meter palette with a
  falling peak marker; the master strip meters with K-system ballistics
  as LED segments in the K-system palette. Level and peak bars move
  with the standard falloff rate and carry no easing.
- **Readouts** — the fader level and the peak level in boxes on the
  button fill; the peak readout turns the error text color over full
  scale and shows the maximum observed since the last reset, so the
  digits stay steady while the bar marker decays. Clicking the peak
  readout clears it.
- **State chips and routing** — the channel state pills (see
  [Channel state buttons](#channel-state-buttons)) are centered on the
  strip and the routing selector fills the trailing rows. The route
  selector carries no unroute button; unroute lives in its context
  menu. Fader, balance, route-selector and plugin-slot menus open on
  right click.

The track inspector's fader section reuses the same controls —
balance, state chips, readouts, the fader with its legend, and the
meters with theirs — stacked beside the fader to fit the narrower
panel.

### Track event activity indicator

A decorative 4 × 4 dot in an 18 px tall container, placed immediately
before the channel state buttons on track headers. It lights for
note-on, note-off, and all-notes-off batches: an accent-derived indicator
fill (the accent at 3:1 against the page) colors the dot
immediately, holds for 120 ms, then fades over the standard 200 ms
animation duration; a new batch relights it and restarts the hold. At
rest the dot takes the button fill with a 1 px `mid` border.

### Menus and menu items

Menus and menu items sit on the shared popup surface. Items
are 24 px tall, radius 4, inset 1 px inside the popup with an 8 px text pad,
`semiBoldTextFont`; checkable items show a check glyph, submenus an arrow.
Separators are a 1 px rule with 4 px vertical margins and 1 px side insets.
Items with an associated shortcut show it right-aligned in the trailing
padding in `fadedTextFont` (11 px Normal) at 62 % text opacity with a
minimum 16 px gap from the label; submenu rows and rows without a shortcut
reserve nothing.

| State | Fill | Text |
|---|---|---|
| Default | transparent | `windowText` |
| Highlighted (hover/selection) | accent `#FFAE00` | dark `#161616` |
| Pressed | strengthened accent | dark |

### Lists

24 px rows
with radius 4 and a 6 px text pad, `semiBoldTextFont`, 24 px icons; section
headers use bold labels (list heading). This is the shared item spec also
used by combo popup and menu items. Alternating row backgrounds use
`alternateBackgroundColor` (see [Core tokens](#core-tokens)).

| State | Fill | Text |
|---|---|---|
| Default | transparent | `textColor` |
| Hovered | contrast-blended button ≈ `#414141` | unchanged |
| Selected (highlighted) | accent `#FFAE00` | dark `#161616` |
| Pressed | strengthened | unchanged |

Two-line list rows share one row anatomy: 40 px rows with a medium title
and a small subtitle at 55 % opacity — falling back to a static string
(e.g. a type or format label) when no subtitle exists, never an empty
second line — plus 16 px leading glyphs and alternating
`alternateBackgroundColor` fills. The 40 px height is a deliberate
exception to the 24 px row metric for two-line rows. Suffix action buttons
follow the toolbar-button rules (24 px hit area, 16 px glyph, radius 6,
white @ 10 % hover overlay) and are revealed on row hover or keyboard
focus; a checked action stays visible at rest. Additional actions live
behind a "…" button that opens the shared menu. Selection follows the
table above, with all content — text and glyphs — switching to dark on
the accent fill. Rows also serve as plain setting rows (title + subtitle
+ always-visible suffix controls, no interactions) in preferences-style
forms.

### Cards and grouped rows

Cards group related two-line rows ([Lists](#lists)) into one surface: a
`cardColor` fill with `rounded.lg` corners, no border and no inner padding —
rows run edge to edge and keep their transparent resting fill.

The optional group header sits 4 px above the card: a `semiBoldTextFont`
title, a `smallTextFont` subtitle at 55 % opacity, and 16 px suffix action
buttons on the trailing edge (always visible, following the toolbar-button
rules).

Rows on a card deviate from plain lists in one way: the hovered, focused and
pressed states derive from `cardColor` instead of the button surface.

| State | Fill | Text |
|---|---|---|
| Default | `cardColor` (row: transparent) | `textColor` |
| Hovered / focus row | contrast-blended card (≈ `#2B2B2B`) | unchanged |
| Pressed row | strengthened | unchanged |
| Selected row | accent `#FFAE00` | dark `#161616` |

### Notifications

User-facing events surface through a three-tier model. Toasts are the
attention layer, the notification center (bell + history popover) is the
memory layer, and modal dialogs stay reserved for blocking errors:

| Tier | Surface | Gets |
|---|---|---|
| Attention | toast (transient) | info, success, warning, error |
| Memory | bell + history popover | every notification is recorded here, including those surfaced as modals |
| Interruption | modal dialog | critical only |

**Toast anatomy.** A floating popup whose surface is defined directly
in OKLCH: the severity hue at lightness 0.28 in dark mode and 0.90 in
light mode, chroma 0.06 clipped to the sRGB gamut in both modes to keep
perceived saturation consistent across themes; info has no severity hue
and uses a neutral gray at the same lightness. Severity surfaces
separate from the page by hue in addition to the shared popup recipe
(4 px radius, raised shadow) with one deviation: a 1 px `mid` border in
place of the shared popup's `backgroundAppendColor` — a stronger edge
for a surface floating over arbitrary content; the neutral info
surface separates by the border and shadow alone, like every popup
surface. A 16 px severity glyph (aligned with the title line) takes the
severity hue with the lightness adjustment applied where the surface
requires it; the bell badge fill keeps the full-strength token. The
title uses
`semiBoldTextFont` and elides after one line; an optional detail line
uses `fadedTextFont`
(wrapped, elided after ~3 lines to accommodate translation expansion,
spanning the full content width beneath the glyph),
coalesced events show a "×N" chip after the title (`smallTextFont` on a
solid `mid` pill), and a low-emphasis
close button (real and focusable) sits on the trailing edge of the
title line. An
optional single action — a real, focusable text button in the palette
`link` color — sits below the detail line, aligned to the trailing
edge; activating it performs the
action and dismisses the toast. Secondary
text — the detail line and the chip — renders `textColor` at 70 %
opacity, which keeps ≥4.5:1 contrast on every toast background. Toasts
are 360 px wide — the shared floating-surface width — with 12 px content
padding; the close button is a 24 × 24 flat target with a 16 px
`cross-small-symbolic` glyph.

**Severity language:**

| Severity | Glyph | Glyph color | Background (dark / light) | Lifetime |
|---|---|---|---|---|
| Info | `info-outline-symbolic` | `textColor` | `#292929` / `#DEDEDE` | 5 s |
| Success | `check-round-outline-symbolic` | `successColor` | `#003229` / `#B4ECDE` | 5 s |
| Warning | `warning-outline-symbolic` | `warningColor` | `#332800` / `#ECDEB1` | 10 s |
| Error | `cross-small-circle-outline-symbolic` | `errorColor` | `#421C19` / `#FFCFCA` | 30 s |
| Critical | `cross-small-circle-outline-symbolic` | `errorColor` | — | modal dialog |

`recordColor` and `errorColor` are distinct: record marks the *capture
intent* of the user — recording is a mode, not a problem — while error
marks a *failure* that has already happened or a destructive action
*about to* happen (delete, Don't Save).
Critical marks failures that block further work or risk data loss
(project failed to load, audio device lost); it interrupts via modal
dialog and never appears as a toast.

**Behavior.** Toasts enter by sliding down 8 px from beneath the
toolbar while fading in (200 ms `OutExpo` — the popup-enter convention)
and exit with a plain fade. Up to 3 are visible at once, newest on top;
further events queue and appear in arrival order as slots free up — no
severity preempts another, and every event keeps its place (an error
holds its slot for its full 30 s lifetime). Two events
coalesce when they share severity, title and context tag: the visible
toast's ×N count is incremented and its dismissal timer restarts.
Queued events coalesce the same way, bumping the queued count. A
context tag identifies the event's source and is assigned by the
producer (e.g. `plugin:<uuid>`, `export`). Hovering the toast — or
focusing its close button — pauses the dismissal timer; clicking the
body or the close button dismisses. Toasts never take focus on
appearance; the close button remains tab-reachable, and toast buttons
follow the main content in the tab order. `Escape` dismisses
the topmost toast when no menu, popup, or dialog is open. Every
notification is recorded in the history (including those surfaced as
modals), so a missed, expired, or queued toast loses no information —
the badge
on the bell keeps unseen warnings and errors visible until the toast is
dismissed or the popover is opened. Toasts sit in the top trailing corner, just below the main
toolbar, aligned 16 px from the trailing window edge (top-right in
left-to-right layouts, mirrored in RTL), and expose their title as the
accessible name and their detail as the accessible description. Toasts
are announced by the platform screen-reader announcement mechanism when
they appear; no focus change is involved.

**Notification center.** A bell (`bell-outline-symbolic`) at the
trailing end of the main toolbar badges the number of unacknowledged
warning/error occurrences — the history keeps one row per occurrence,
so a recurring problem counts once per unseen event — filled with the
color of the highest unacknowledged
severity and capped
at "9+". Critical events never badge the bell — dismissing their modal
acknowledges them; they appear in the history like every other event.
The numeral keeps ≥4.5:1 against its fill in every combination (see
[Buttons](#buttons)). Its popover, at the shared floating-surface width,
lists the retained
history — the most recent 100
events, session-only, not persisted across restarts — on the standard
popup surface: severity glyph, title, elided detail, locale-aware
relative timestamp, and a Clear All action (immediate, not
undoable). Opening it marks everything seen. Explicitly dismissing a
toast — close button, click, Escape, or its action — acknowledges
every occurrence it absorbed; expiry does not acknowledge. Events
arriving while the popover is open join the history immediately and are
marked seen when it closes.

### Clips

Clips render as rounded bodies tinted by the clip's own color, or the
track color where the clip has none. All surface colors derive in a
single OKLCH pass from the source hue, so any track color lands at a
consistent depth in both modes:

| Part | Dark mode | Light mode |
|---|---|---|
| Body | the hue at L 0.30, C 0.065 | the hue at L 0.89, C 0.06 |
| Border | the hue at the body's chroma, L + 0.08, 1 px | the hue at the body's chroma, L − 0.05, 1 px |
| Header band | the hue at the body's chroma, L − 0.08 — a flat band reserved above the content | the hue at the body's chroma, L − 0.08 — a flat band reserved above the content |
| Content ink | the hue at C 0.21, L 0.60 | the hue at C 0.18, L 0.44 |

Chroma clips to the sRGB gamut in both modes. The body is a shadowed
tint of the hue — dark, low-chroma — so the large area stays
quiet and the content carries the color, the way human vision reads
saturation best: in small elements. Achromatic sources yield gray
surfaces. The body fill draws at 75 % opacity so the lane grid reads
through and stacked clips stay mutually legible; the border and
content ink stay opaque. Content ink covers MIDI notes, audio
waveforms, automation curves, loop lines and content badges —
graphics, holding ≥ 3:1 against every body the recipe can produce
(worst ≈ 3.2 — the ink sits at the deepest saturation the contract
allows);
text that sits directly on the body (chord names inside clips)
follows the polarity rule instead (`polarityTextColor`, ≥ 4.5:1).
Derived values are never hand-adjusted, they are re-derived with the
rule when a surface changes.

**Anatomy.** Every clip reserves a header zone at the top — a flat
band in the scrim color carrying the name and the trailing header
badges — and all content lives in the zone below it. The header is
part of the clip's layout, not an overlay: nothing ever draws under
the name, so the name needs no outline or scrim gradient and stays
legible at every clip height. The name sits top-left in
`arrangerObjectTextFont` in the mode's text color, elided; the trailing header
edge holds a ⭯ badge when the clip is looped — in the body's polarity
ink — and optional content badges (such as an AI-attribution tag); the
name elides around the space they reserve. Content — MIDI notes,
waveforms, automation curves, chord names — reflows into the zone
below the band. Loop points draw dashed 1 px vertical lines in the
content ink over the whole clip height. Body corners take the 6 px
toolbutton radius.

**States** (uniform tints toward the mode's polarity ink — identical
gain on every hue; selection and hover/press stack):

| State | Treatment |
|---|---|
| Hovered | body tinted 17 % toward polarity ink |
| Pressed (drag, resize) | body tinted 26 % toward polarity ink |
| Selected | body tinted 20 % toward polarity ink (stacking with hover/press), plus the [Selection](#selection) outline; name bold |
| Muted track | whole clip renders fully desaturated — every part at zero chroma — and fades to 50 % opacity; for achromatic sources the fade is the only muted cue |
| Disabled | unchanged (70 % object opacity per the shared rule) |

Worked example (teal, hue 185°; orange, hue 70°):

| | Body | Border | Header band | Content ink |
|---|---|---|---|---|
| Teal, dark | `#003631` | `#054D47` | `#00211D` | `#009488` |
| Teal, light | `#AEE8E0` | `#9ED8CF` | `#95CEC6` | `#006058` |
| Orange, dark | `#422700` | `#583C17` | `#2A1500` | `#B17000` |
| Orange, light | `#F5D5B0` | `#E4C4A1` | `#DBBB97` | `#744700` |

### Non-clip arranger objects

Arranger objects outside clips share the clip recipe: `contentColor`
re-derives the clip content-ink constants and `labelColors` the clip
body/border constants from the object's own color, else the track
color. The role follows the element's footprint — small elements
carry saturation, large spans stay quiet:

| Object family | Role | Treatment |
|---|---|---|
| MIDI notes, velocity bars, automation points | content | solid content ink |
| Markers | label | quiet name capsule at 75 % opacity with the recipe border, plus a content-ink pennant whose notch tip sits on the marker's position; the start/end markers carry directional bar-and-triangle glyphs (`\|>` / `<\|`) centered on the position and always display their canonical names |
| Editor waveforms (audio) | content | content-ink waveform |
| Automation curves (editor) | content | content-ink stroke; the curve-derived gradient fill (ink at 30 % → 5 %, fading down), identical to in-clip curves |
| Scale objects | label | tinted span at 75 % opacity with the recipe border, plus a 4 px content-ink ribbon, inset 2 px, along the span's left edge — the span stays quiet, the ribbon is the findable anchor |
| Chord events | label | tinted pill at 75 % opacity with the recipe border; the name takes the mode's text color |
| Tempo / time-signature objects | label | tinted badge at 75 % opacity with the recipe border |

Achromatic sources yield gray in both roles. Hover, press, selection
and muted states run the shared object state pipeline over the
derived colors ([Selection](#selection)). Editors and the timeline
share the same views, so a MIDI note or chord pill renders identically
inside a clip and in its editor.

### Selection

Selected arranger objects (clips, chords, MIDI notes, automation points,
markers, and tempo-map badges) draw a 1 px `textColor` outline around
their bounds, following each object's corner radius (fully round for
automation points). On top of the outline, the fill follows the object
family's selected-state rule (clips: [Clips](#clips)) and the object
name is rendered bold.

### Playhead

A 2 px full-height accent line in the arranger; it switches to
`recordColor` while the transport records. A same-color glow hugs the
line — accent at rest, `recordColor` while recording — and a small cap
at the ruler marks its
position. While the transport records, the record indicators blink —
the transport record button's icon and the status bar's REC indicator
(a record-red dot and "REC" text): one 1 s ease-in-out cycle between
full and 25 % opacity and back, continuing under reduced motion.

## Do's and Don'ts

- Do use the accent for selection, keyboard focus, toggled states, and
  at most one primary action per view.
- Do make the accept button the dialog's only emphasized button;
  destructive actions are never the default.
- Don't introduce one-off colors; derive hover/press states with the rules in
  [State derivation rules](#state-derivation-rules) or add a named token.
- Do keep controls on the 4 px spacing grid and the 24 px control height.
- Don't mix corner radii: 9 px buttons/combos/tabs, 6 px toolbuttons, 4 px
  text fields, checkboxes, and popups.
- Do give accent fills the text polarity that passes AA — page color in
  dark mode, base text color in light mode.
- Don't use `recordColor` outside recording contexts (record buttons, the
  playhead while recording, armed states).
- Severity colors (`successColor`, `warningColor`, `errorColor`) are
  reserved for notification surfaces (toasts, history rows, alert
  dialogs, severity glyphs, bell badge), destructive actions
  (destructive buttons, delete/cut tool feedback), over-level metering,
  and inline form validation.
- Do animate color and border-width changes at 200 ms `OutExpo`.
- Don't hardcode color values in components; consume theme tokens or
  palette roles.

## Theme Switching

The theme can be flipped between dark and light at runtime; every token,
palette role, and derived state follows automatically. The accent color
follows the mode from `accentToken`; the accent rules are described in
[Core tokens](#core-tokens).
