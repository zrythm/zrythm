// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <optional>

#include "dsp/audio_port.h"
#include "dsp/cv_port.h"
#include "dsp/graph_node.h"
#include "dsp/midi_port.h"
#include "utils/iobject_registry.h"
#include "utils/math_utils.h"
#include "utils/traits.h"
#include "utils/typed_uuid_reference.h"
#include "utils/units.h"
#include "utils/uuid_identifiable_object.h"

#include <QStringList>
#include <QtQmlIntegration/qqmlintegration.h>

#include <farbot/RealtimeObject.hpp>
#include <nlohmann/json_fwd.hpp>

using namespace std::string_view_literals;

namespace zrythm::dsp
{

class ParameterRange
{
  Q_GADGET
  QML_VALUE_TYPE (parameterRange)
  Q_PROPERTY (float defaultNormalizedValue READ defaultNormalizedValue CONSTANT)

public:
  enum class Type
  {
    /**
     * @brief Linearly-scaled float parameter.
     */
    Linear,

    /**
     * @brief Whether the port is a toggle (on/off).
     *
     * @see Trigger
     */
    Toggle,

    /** Whether the port is an integer. */
    Integer,

    /**
     * @brief Parameter is a gain amplitude (0-2.0)
     *
     * @note This is a special logarithmic-scaled parameter for gain
     * parameters.
     */
    GainAmplitude,

    /** Logarithmic-scaled float parameter. */
    Logarithmic,

    /** Port's only reasonable values are its scale points. */
    Enumeration,

    /**
     * Trigger parameters are set to on to trigger a change during
     * processing and then turned off at the end of each cycle.
     *
     * Used trigger eg, transport play/pause.
     */
    Trigger,
  };
  Q_ENUM (Type)

  /**
   * Unit to be displayed in the UI.
   */
  enum class Unit : std::uint8_t
  {
    None,
    Hz,
    MHz,
    Db,
    Degrees,
    Seconds,

    /** Milliseconds. */
    Ms,

    /** Microseconds. */
    Us,
  };

  static utils::Utf8String unit_to_string (Unit unit);

public:
  ParameterRange () = default;

  ParameterRange (Type type, float min, float max, float zero = 0.f, float def = 0.f)
      : type_ (type), minf_ (min), maxf_ (max),
        zerof_ (std::clamp (zero, min, max)), deff_ (std::clamp (def, min, max))
  {
  }

  static ParameterRange make_toggle (bool default_val)
  {
    return { Type::Toggle, 0.f, 1.f, 0.f, default_val ? 1.f : 0.f };
  }
  static ParameterRange make_gain (float max_val)
  {
    return { Type::GainAmplitude, 0.f, max_val, 0.f, 1.f };
  }

  static ParameterRange make_enumeration (
    std::vector<utils::Utf8String> labels,
    size_t                         default_index = 0)
  {
    if (labels.empty ())
      {
        throw std::invalid_argument (
          "Enumeration parameter requires at least one label");
      }
    if (default_index >= labels.size ())
      {
        throw std::invalid_argument (
          "default_index out of range for enumeration labels");
      }
    const auto     count = static_cast<float> (labels.size ());
    ParameterRange range{
      Type::Enumeration, 0.f, count - 1.f, 0.f,
      static_cast<float> (default_index)
    };
    range.enum_labels_ = std::move (labels);
    return range;
  }

  /**
   * @brief Returns the number of enum entries.
   */
  Q_INVOKABLE size_t enumCount () const { return enum_labels_.size (); }

  /**
   * @brief Converts a normalized value to an enum index.
   */
  Q_INVOKABLE size_t enumIndex (float normalized_val) const
  {
    const auto real = convertFrom0To1 (normalized_val);
    assert (!enum_labels_.empty ());
    const auto idx = static_cast<size_t> (std::max (std::round (real), 0.f));
    return std::min (idx, enum_labels_.size () - 1);
  }

  /**
   * @brief Returns the normalized value for a given enum index.
   */
  Q_INVOKABLE float normalizedEnumValue (size_t index) const
  {
    assert (index < enum_labels_.size ());
    if (enum_labels_.size () == 1)
      return 0.f;
    return convertTo0To1 (static_cast<float> (index));
  }

  /**
   * @brief Returns the label for a given enum index.
   */
  const auto &enum_label (size_t index) const
  {
    return enum_labels_.at (index);
  }

  Q_INVOKABLE QString enumLabel (int index) const
  {
    if (index < 0 || static_cast<size_t> (index) >= enum_labels_.size ())
      return {};
    return enum_label (static_cast<size_t> (index)).to_qstring ();
  }

  template <utils::EnumType E> float normalized_from_enum (E value) const
  {
    assert (type_ == Type::Enumeration);
    const auto index = static_cast<size_t> (value);
    assert (index < enum_labels_.size ());
    return normalizedEnumValue (index);
  }

  template <utils::EnumType E> E enum_value (float normalized_val) const
  {
    assert (type_ == Type::Enumeration);
    return static_cast<E> (enumIndex (normalized_val));
  }

  constexpr float clamp_to_range (float val) const
  {
    return std::clamp (val, minf_, maxf_);
  }

  Q_INVOKABLE float convertFrom0To1 (float normalized_val) const;
  Q_INVOKABLE float convertTo0To1 (float real_val) const;

  /**
   * @brief The default value converted to the normalized 0-1 range.
   */
  float defaultNormalizedValue () const { return convertTo0To1 (deff_); }

  Q_INVOKABLE bool isToggled (float normalized_val) const
  {
    assert (type_ == ParameterRange::Type::Toggle);
    return utils::math::floats_equal (convertFrom0To1 (normalized_val), 1.f);
  }

  friend void to_json (nlohmann::json &j, const ParameterRange &p);
  friend void from_json (const nlohmann::json &j, ParameterRange &p);

public:
  Type type_{ Type::Linear };

  /** Parameter unit. */
  Unit unit_{};

  /**
   * Minimum, maximum and zero values for this parameter.
   */
  float minf_{ 0.f };
  float maxf_{ 1.f };

  /**
   * The zero position of the port.
   *
   * For example, in balance controls, this will be the middle.
   */
  float zerof_{ 0.f };

  /**
   * @brief Default value.
   */
  float deff_{ 0.f };

  /**
   * @brief Labels for Enumeration type parameters.
   */
  std::vector<utils::Utf8String> enum_labels_;

  BOOST_DESCRIBE_CLASS (
    ParameterRange,
    (),
    (type_, unit_, minf_, maxf_, zerof_, deff_),
    (),
    ())
};

DEFINE_UUID_TYPE (ProcessorParameterUuid)

/**
 * @brief Processor parameter that accepts automation and modulation sources and
 * integrates with QML and the DSP graph.
 */
class ProcessorParameter : public utils::UuidIdentifiableObject
{
  Q_OBJECT
  // Read-only from QML: writes must state their intent via the invokable
  // setBaseValue() (value sync) or setBaseValueByUser() (user edits)
  Q_PROPERTY (float baseValue READ baseValue NOTIFY baseValueChanged)
  Q_PROPERTY (QString label READ label CONSTANT)
  Q_PROPERTY (QString description READ description CONSTANT)
  Q_PROPERTY (QStringList groupPath READ groupPath CONSTANT)
  Q_PROPERTY (zrythm::dsp::ParameterRange range READ range CONSTANT)
  Q_PROPERTY (bool automatable READ automatable CONSTANT)
  Q_PROPERTY (
    bool automatedOrModulated READ automatedOrModulated NOTIFY
      automatedOrModulatedChanged)
  QML_ELEMENT
  QML_UNCREATABLE ("")

public:
  DEFINE_UUID_IDENTITY (ProcessorParameterUuid)
  struct UniqueId final
      : type_safe::strong_typedef<UniqueId, utils::Utf8String>,
        type_safe::strong_typedef_op::equality_comparison<UniqueId>,
        type_safe::strong_typedef_op::relational_comparison<UniqueId>
  {
    using type_safe::strong_typedef<UniqueId, utils::Utf8String>::strong_typedef;

    explicit UniqueId () = default;

    static_assert (utils::StrongTypedef<UniqueId>);

    std::size_t hash () const { return qHash (type_safe::get (*this).view ()); }
  };
  static_assert (std::regular<UniqueId>);

  using Resolver =
    std::function<QPointer<ProcessorParameter> (const UniqueId &unique_id)>;

  ProcessorParameter (
    utils::IObjectRegistry &registry,
    UniqueId                unique_id,
    ParameterRange          range,
    utils::Utf8String       label,
    QObject *               parent = nullptr);

  /**
   * @brief Provides the automation value for a given sample position.
   *
   * @param sample_position The sample position in the timeline to get the
   * automation value for.
   *
   * This allows for flexibility in how automation is obtained (e.g. call once
   * to get the automation value for the entire cycle for efficiency, or call for
   * each sample position for sample-accurate automation), or every few samples.
   *
   * @return The normalized automation value (0.0-1.0) at the given sample
   * position, or std::nullopt if no automation is available.
   */
  using AutomationValueProvider =
    std::function<std::optional<float> (units::sample_t sample_position)>;

  // ========================================================================
  // QML Interface
  // ========================================================================

  QString label () const { return label_.to_qstring (); }
  QString description () const { return description_->to_qstring (); }
  bool    automatable () const { return automatable_; }

  /**
   * @brief Whether automation or modulation can change the value.
   *
   * True while an automation provider is set or the modulation input port
   * is attached to the graph.
   */
  bool automatedOrModulated () const;

  /**
   * @brief Path of parameter groups this parameter belongs to.
   *
   * E.g. { "Osc", "Filter" } for a parameter in the "Filter" group nested
   * under "Osc". Empty when the parameter is ungrouped.
   */
  QStringList groupPath () const;

  const auto &range () const { return range_; }

  float baseValue () const { return base_value_.load (); }

  /**
   * @brief Sets the base value without user-edit attribution.
   *
   * For value synchronization (plugin-reported values, state loads,
   * initialization). Deliberate user edits must go through @ref
   * setBaseValueByUser instead.
   */
  Q_INVOKABLE void setBaseValue (float newValue) [[clang::blocking]]
  {
    newValue = std::clamp (newValue, 0.f, 1.f);
    if (qFuzzyCompare (base_value_, newValue))
      return;
    base_value_ = newValue;
    Q_EMIT baseValueChanged (newValue);
  }

  /**
   * @brief Sets the base value as a deliberate user edit.
   *
   * Like @ref setBaseValue, but additionally emits @ref baseValueEditedByUser
   * when the value actually changed. User-facing write paths (UI controls,
   * undo commands, MIDI mappings) use this so listeners can distinguish
   * deliberate edits from value synchronization.
   *
   * @note For continuous drags, begin/endUserGesture() additionally
   * suppresses automation/modulation for the duration of the gesture.
   */
  Q_INVOKABLE void setBaseValueByUser (float newValue) [[clang::blocking]]
  {
    const auto old_value = baseValue ();
    setBaseValue (newValue);
    const auto stored_value = baseValue ();
    if (!qFuzzyCompare (old_value, stored_value))
      {
        Q_EMIT baseValueEditedByUser (stored_value);
      }
  }

  Q_INVOKABLE void resetBaseValueToDefault () [[clang::blocking]]
  {
    setBaseValueByUser (range_.defaultNormalizedValue ());
  }
  Q_SIGNAL void baseValueChanged (float value);

  /**
   * @brief Emitted when automatedOrModulated() changes.
   */
  Q_SIGNAL void automatedOrModulatedChanged ();

  /**
   * @brief Emitted after @ref baseValueChanged when the change came from a
   * deliberate user edit (@ref setBaseValueByUser).
   */
  Q_SIGNAL void baseValueEditedByUser (float value);

  /**
   * @brief Returns the current (normalized) value after any automation and
   * modulation has been applied.
   */
  Q_INVOKABLE float currentValue () const { return last_modulated_value_; }

  /**
   * @brief Returns the value after automation, but before modulation has been
   * applied.
   *
   * Intended to be used in the UI.
   */
  Q_INVOKABLE float valueAfterAutomationApplied () const
  {
    return last_automated_value_.load ();
  }

  /**
   * @brief Marks the start/end of a continuous user adjustment (e.g. a
   * slider drag), during which automation/modulation is ignored in favor of
   * the dragged value.
   *
   * @note For user-edit attribution (which fires on actual value changes,
   * including discrete edits), see setBaseValueByUser().
   */
  Q_INVOKABLE void beginUserGesture ()
  {
    during_gesture_.store (true);
    Q_EMIT userGestureStarted ();
  }
  Q_INVOKABLE void endUserGesture ()
  {
    during_gesture_.store (false);
    Q_EMIT userGestureFinished ();
  }
  Q_SIGNAL void userGestureStarted ();
  Q_SIGNAL void userGestureFinished ();

  /**
   * @brief Processes automation and modulation.
   *
   * The parameter has no node of the graph. Its modulation sources are in
   * the wiring entry.
   *
   * @pre wiring.parameter is this parameter.
   */
  void process (
    const graph::NodeWiring::Parameter &wiring,
    dsp::graph::ProcessBlockInfo        time_nfo,
    const dsp::ITransport              &transport,
    const dsp::TempoMap &tempo_map) noexcept [[clang::nonblocking]];

  /**
   * @brief The change of this parameter since the last cycle that reported
   * it.
   *
   * The modulated value of the last process() call is compared with the
   * value reported before. On a difference the value is reported and the
   * change is returned.
   *
   * @pre process() ran for the current cycle, on the audio thread.
   *
   * @param index The position of this parameter in the parameters of the
   * node that processes it.
   */
  [[nodiscard]] std::optional<graph::NodeWiring::ParameterChange>
  take_change (size_t index) noexcept [[clang::nonblocking]];

  /**
   * @brief Sets the automation value provider that process() invokes.
   *
   * Every process() call that starts after this call returns invokes the
   * new provider. The call waits until the audio thread ended its
   * invocation of the previous provider, then destroys that provider
   * before it returns.
   *
   * @pre Called on the thread of this parameter. The call emits
   * automatedOrModulatedChanged() when the automated-or-modulated state
   * changes.
   */
  void
  set_automation_provider (AutomationValueProvider provider) [[clang::blocking]];

  /**
   * @brief Removes the automation value provider.
   *
   * Every process() call that starts after this call returns finds no
   * provider. The call waits until the audio thread ended its invocation
   * of the provider, then destroys the provider before it returns.
   *
   * @pre Called on the thread of this parameter. The call emits
   * automatedOrModulatedChanged() when the automated-or-modulated state
   * changes.
   */
  void unset_automation_provider () [[clang::blocking]];

  /** @brief Whether an automation value provider is set. */
  bool hasAutomationProvider () const { return has_automation_provider_; }

  PortUuidReference get_modulation_input_port_ref () const
  {
    return modulation_input_uuid_;
  }

  /**
   * @brief Configures the modulation input port.
   *
   * Sets the port's attachment rule and makes changes to its attachment
   * emit automatedOrModulatedChanged(). Call again after replacing the
   * modulation input port.
   */
  void setup_modulation_input_port ();

  void set_description (utils::Utf8String descr)
  {
    description_ = std::move (descr);
  }

  /**
   * @brief Sets the group path (outermost group first).
   *
   * An empty path means the parameter is ungrouped. Must be called before
   * the parameter is published to listeners, since the path is exposed as
   * CONSTANT.
   */
  void set_group_path (std::vector<utils::Utf8String> group_path)
  {
    group_path_ = std::move (group_path);
  }

  /** Returns the group path (outermost group first), empty when ungrouped. */
  std::span<const utils::Utf8String> group_path () const { return group_path_; }

  void set_automatable (bool automatable) { automatable_ = automatable; }

  bool hidden () const { return hidden_; }

  const auto &get_unique_id () const { return unique_id_; }

  /** Serialization key of the modulation source port reference; null when
   * the parameter is not modulated. */
  static constexpr auto kModulationSourcePortIdKey = "modulationSourcePortId"sv;

private:
  // Serialization keys
  static constexpr auto kUniqueIdKey = "uniqueId"sv;
  static constexpr auto kRangeKey = "range"sv;
  static constexpr auto kLabelKey = "label"sv;
  static constexpr auto kSymbolKey = "symbol"sv;
  static constexpr auto kDescriptionKey = "description"sv;
  static constexpr auto kGroupPathKey = "groupPath"sv;
  static constexpr auto kAutomatableKey = "automatable"sv;
  static constexpr auto kHiddenKey = "hidden"sv;
  static constexpr auto kBaseValueKey = "baseValue"sv;
  friend void to_json (nlohmann::json &j, const ProcessorParameter &p);
  friend void from_json (const nlohmann::json &j, ProcessorParameter &p);

private:
  /**
   * @brief Unique ID of this parameter.
   */
  UniqueId unique_id_;

  /**
   * @brief Parameter range (min, max, default, etc.).
   *
   * This member must not be mutated while the audio engine is active (i.e.,
   * while process() may be called concurrently). It is only written to
   * during construction and during project deserialization (from_json), both
   * of which occur while the engine is stopped.
   */
  ParameterRange range_;

  /** Human readable label. */
  utils::Utf8String label_;

  /**
   * @brief Base (normalized) value set by the user in the UI.
   */
  std::atomic<float> base_value_;

  /**
   * @brief Whether we are currently doing a user gesture.
   *
   * If true, automation and modulation will be skipped.
   */
  std::atomic_bool during_gesture_;

  /**
   * @brief Cached value of the base value after automation and before
   * modulation is applied.
   *
   * @warning Only intended to be used for UI integration (read-only). Do not
   * use for any other purpose.
   */
  std::atomic<float> last_automated_value_;

  /**
   * @brief Cached value of the base value after automation and modulation are
   * applied.
   *
   * @warning Only intended to be used for UI integration (read-only). Do not
   * use for any other purpose.
   *
   * This should be equal to juce parameter's getValue().
   */
  std::atomic<float> last_modulated_value_;

  /**
   * @brief The modulated value that the last cycle reported for this
   * parameter.
   *
   * Before the first cycle it is the base value of the parameter as it was
   * at construction or as from_json() loaded it. From then on only
   * take_change() reads and writes it, on the audio thread.
   */
  float last_reported_value_;

  /**
   * @brief Input CV port for modulation, if parameter is modulatable.
   *
   * Real-time modulation sources (sources that act on the base parameter
   * value) are expected to connect to this.
   */
  PortUuidReference modulation_input_uuid_;

  /**
   * @brief The automation value provider of the audio thread.
   *
   * The audio thread holds the provider only while process() invokes it.
   * A setter replaces the provider and waits for that hold to end before
   * the previous provider is destroyed.
   */
  farbot::RealtimeObject<
    std::optional<AutomationValueProvider>,
    farbot::RealtimeObjectOptions::nonRealtimeMutatable>
    automation_value_provider_;

  /**
   * @brief Whether @ref automation_value_provider_ holds a provider.
   *
   * Written by the setters and read on the thread of the parameter. The
   * audio thread does not read it.
   */
  bool has_automation_provider_{};

  /** Unique symbol. */
  std::optional<utils::Utf8String> symbol_;

  /** Description, if any, to be shown in tooltips. */
  std::optional<utils::Utf8String> description_;

  /** Group path (outermost group first); empty when ungrouped. */
  std::vector<utils::Utf8String> group_path_;

  // Automatable (via automation provider or modulation)
  bool automatable_{ true };

  // Not on GUI
  bool hidden_{};

  BOOST_DESCRIBE_CLASS (
    ProcessorParameter,
    (utils::UuidIdentifiableObject),
    (),
    (),
    (unique_id_,
     range_,
     label_,
     base_value_,
     modulation_input_uuid_,
     symbol_,
     description_,
     automatable_,
     hidden_))
};

inline auto
format_as (const ProcessorParameter::UniqueId &id)
{
  return type_safe::get (id).view ();
}

using ProcessorParameterPtrVariant = std::variant<ProcessorParameter *>;
}

DEFINE_UUID_HASH_SPECIALIZATION (zrythm::dsp::ProcessorParameter::Uuid)

namespace zrythm::dsp
{

using ProcessorParameterUuidReference =
  utils::TypedUuidReference<ProcessorParameter>;

} // namespace zrythm::dsp

namespace std
{
template <> struct hash<zrythm::dsp::ProcessorParameter::UniqueId>
{
  size_t operator() (const zrythm::dsp::ProcessorParameter::UniqueId &id) const
  {
    return id.hash ();
  }
};
}
