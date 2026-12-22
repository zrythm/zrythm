// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cassert>
#include <functional>
#include <optional>
#include <utility>

#include "dsp/parameter.h"
#include "dsp/port_all.h"
#include "utils/enum_utils.h"
#include "utils/registry_utils.h"
#include "utils/serialization.h"
#include "utils/utf8_string.h"

#include <QThread>
#include <QtAssert>

#include <farbot/RealtimeObject.hpp>

namespace zrythm::dsp
{
utils::Utf8String
ParameterRange::unit_to_string (Unit unit)
{
  constexpr std::array<std::u8string_view, 8> port_unit_strings = {
    u8"none", u8"Hz", u8"MHz", u8"dB", u8"°", u8"s", u8"ms", u8"μs",
  };
  return port_unit_strings.at (ENUM_VALUE_TO_INT (unit));
}

float
ParameterRange::convertFrom0To1 (float normalized_val) const
{
  if (type_ == Type::Logarithmic)
    {
      const auto minf = utils::math::floats_equal (minf_, 0.f) ? 1e-20f : minf_;
      const auto maxf = utils::math::floats_equal (maxf_, 0.f) ? 1e-20f : maxf_;
      normalized_val =
        utils::math::floats_equal (normalized_val, 0.f) ? 1e-20f : normalized_val;

      /* see http://lv2plug.in/ns/ext/port-props/port-props.html#rangeSteps */
      return minf * std::pow (maxf / minf, normalized_val);
    }
  if (type_ == Type::Toggle)
    {
      return normalized_val >= 0.001f ? 1.f : 0.f;
    }
  if (type_ == Type::GainAmplitude)
    {
      return utils::math::get_amp_val_from_fader (normalized_val);
    }

  return minf_ + (normalized_val * (maxf_ - minf_));
}

float
ParameterRange::convertTo0To1 (float real_val) const
{
  if (type_ == Type::Logarithmic)
    {
      if (real_val <= 0.f)
        return 0.f;

      const auto minf = utils::math::floats_equal (minf_, 0.f) ? 1e-20f : minf_;
      const auto maxf = utils::math::floats_equal (maxf_, 0.f) ? 1e-20f : maxf_;

      /* see http://lv2plug.in/ns/ext/port-props/port-props.html#rangeSteps */
      const float normalized =
        std::log (real_val / minf) / std::log (maxf / minf);
      return std::clamp (normalized, 0.f, 1.f);
    }
  if (type_ == Type::Toggle)
    {
      return real_val;
    }
  if (type_ == Type::GainAmplitude)
    {
      return utils::math::get_fader_val_from_amp (real_val);
    }

  const auto sizef = maxf_ - minf_;
  return (sizef - (maxf_ - real_val)) / sizef;
}

void
to_json (nlohmann::json &j, const ParameterRange &p)
{
  j["type"] = p.type_;
  j["min"] = p.minf_;
  j["max"] = p.maxf_;
  j["def"] = p.deff_;
  j["zero"] = p.zerof_;
  if (p.type_ == ParameterRange::Type::Enumeration)
    {
      j["enumLabels"] = p.enum_labels_;
    }
}

void
from_json (const nlohmann::json &j, ParameterRange &p)
{
  j.at ("type").get_to (p.type_);
  j.at ("min").get_to (p.minf_);
  j.at ("max").get_to (p.maxf_);
  j.at ("def").get_to (p.deff_);
  if (j.contains ("zero"))
    j.at ("zero").get_to (p.zerof_);
  if (p.type_ == ParameterRange::Type::Enumeration)
    {
      if (!j.contains ("enumLabels"))
        {
          throw std::runtime_error (
            "Enumeration parameter missing required 'enumLabels'");
        }
      j.at ("enumLabels").get_to (p.enum_labels_);
      if (p.enum_labels_.empty ())
        {
          throw std::runtime_error (
            "Enumeration parameter has empty enumLabels");
        }
      const auto expected_count =
        static_cast<size_t> (std::round (p.maxf_ - p.minf_ + 1.f));
      if (p.enum_labels_.size () != expected_count)
        {
          throw std::runtime_error (
            fmt::format (
              "Enumeration label count ({}) does not match range ({}-{}+1={})",
              p.enum_labels_.size (), p.minf_, p.maxf_, expected_count));
        }
    }
}

ProcessorParameter::ProcessorParameter (
  utils::IObjectRegistry &registry,
  UniqueId                unique_id,
  ParameterRange          range,
  utils::Utf8String       label,
  QObject *               parent)
    : utils::UuidIdentifiableObject (parent), unique_id_ (std::move (unique_id)),
      range_ (std::move (range)), label_ (std::move (label)),
      base_value_ (range_.convertTo0To1 (range_.deff_)),
      last_reported_value_ (base_value_.load ()),
      modulation_input_uuid_ (
        utils::create_object<
          dsp::CVPort> (registry, label_ + u8" Mod In", dsp::PortFlow::Input))
{
  setup_modulation_input_port ();

  // Modulation inputs stay detached until a connection attaches them, so
  // unmodulated parameters add no nodes to the processing graph.
  if (
    auto * mod_port = modulation_input_uuid_.get_object_as<dsp::CVPort> ();
    mod_port != nullptr)
    {
      mod_port->set_detached (true);
    }
}

void
ProcessorParameter::setup_modulation_input_port ()
{
  auto * mod_port = modulation_input_uuid_.get_object_as<dsp::CVPort> ();
  if (mod_port == nullptr)
    return;
  mod_port->set_attachment_follows_connections (true);
  QObject::disconnect (mod_port, &dsp::Port::detachedChanged, this, nullptr);
  QObject::connect (mod_port, &dsp::Port::detachedChanged, this, [this] () {
    if (has_automation_provider_)
      return;
    Q_EMIT automatedOrModulatedChanged ();
  });
}

bool
ProcessorParameter::automatedOrModulated () const
{
  if (has_automation_provider_)
    return true;
  const auto * mod_port = modulation_input_uuid_.get_object_as<dsp::CVPort> ();
  return mod_port != nullptr && !mod_port->detached ();
}

void
ProcessorParameter::process (
  const graph::NodeWiring::Parameter &wiring,
  dsp::graph::ProcessBlockInfo        time_nfo,
  const dsp::ITransport              &transport,
  const dsp::TempoMap                &tempo_map) noexcept
{
  assert (wiring.parameter == this);

  float current_val = base_value_.load ();

  if (during_gesture_.load ())
    {
      last_automated_value_.store (current_val);
      last_modulated_value_.store (current_val);
      return;
    }

  /* value from the automation provider */
  {
    const decltype (automation_value_provider_)::ScopedAccess<
      farbot::ThreadType::realtime>
      provider_access{ automation_value_provider_ };
    if (provider_access->has_value ())
      {
        const auto val =
          std::invoke (provider_access->value (), time_nfo.transport_position_);
        if (val.has_value ())
          {
            current_val = std::clamp (val.value (), 0.f, 1.f);
            last_automated_value_.store (current_val);
          }
      }
    else
      {
        last_automated_value_.store (current_val);
      }
  }

  /* modulation sources */
  if (wiring.modulation_input != nullptr)
    {
      for (
        const auto &[src_port, config] :
        wiring.modulation_input->sources<dsp::CVPort> ())
        {
          if (!config.enabled_) [[unlikely]]
            continue;

          // modulation value [0, 1]
          auto modulation_base_val =
            src_port->buf_[time_nfo.buffer_offset_.in (units::samples)];

          // if bipolar, convert to [-1, 1]
          if (config.bipolar_)
            {
              modulation_base_val = modulation_base_val * 2.f - 1.f;
            }

          current_val = std::clamp<float> (
            current_val + (modulation_base_val * config.multiplier_), 0.f, 1.f);
        }
    }

  last_modulated_value_.store (current_val);
}

std::optional<graph::NodeWiring::ParameterChange>
ProcessorParameter::take_change (size_t index) noexcept
{
  const float modulated = last_modulated_value_.load ();
  if (utils::math::floats_equal (last_reported_value_, modulated))
    {
      return std::nullopt;
    }
  last_reported_value_ = modulated;
  return graph::NodeWiring::ParameterChange{
    .index = index, .modulated_value = modulated, .param = this
  };
}

void
ProcessorParameter::set_automation_provider (AutomationValueProvider provider)
{
  Q_ASSERT (QThread::currentThread () == thread ());
  const bool was_automated_or_modulated = automatedOrModulated ();
  automation_value_provider_.nonRealtimeReplace (std::move (provider));
  has_automation_provider_ = true;
  if (was_automated_or_modulated != automatedOrModulated ())
    {
      Q_EMIT automatedOrModulatedChanged ();
    }
}

void
ProcessorParameter::unset_automation_provider ()
{
  Q_ASSERT (QThread::currentThread () == thread ());
  const bool was_automated_or_modulated = automatedOrModulated ();
  automation_value_provider_.nonRealtimeReplace (std::nullopt);
  has_automation_provider_ = false;
  if (was_automated_or_modulated != automatedOrModulated ())
    {
      Q_EMIT automatedOrModulatedChanged ();
    }
}

QStringList
ProcessorParameter::groupPath () const
{
  QStringList ret;
  ret.reserve (static_cast<qsizetype> (group_path_.size ()));
  for (const auto &segment : group_path_)
    ret.append (segment.to_qstring ());
  return ret;
}

void
to_json (nlohmann::json &j, const ProcessorParameter &p)
{
  to_json (
    j, static_cast<const ProcessorParameter::UuidIdentifiableObject &> (p));
  j[ProcessorParameter::kUniqueIdKey] = p.unique_id_;
  j[ProcessorParameter::kRangeKey] = p.range_;
  j[ProcessorParameter::kLabelKey] = p.label_;
  if (p.symbol_.has_value ())
    j[ProcessorParameter::kSymbolKey] = *p.symbol_;
  if (p.description_.has_value ())
    j[ProcessorParameter::kDescriptionKey] = *p.description_;
  if (!p.group_path_.empty ())
    j[ProcessorParameter::kGroupPathKey] = p.group_path_;
  j[ProcessorParameter::kBaseValueKey] = p.base_value_.load ();
  j[ProcessorParameter::kAutomatableKey] = p.automatable_;
  j[ProcessorParameter::kHiddenKey] = p.hidden_;
  j[ProcessorParameter::kModulationSourcePortIdKey] = p.modulation_input_uuid_;
}

void
from_json (const nlohmann::json &j, ProcessorParameter &p)
{
  from_json (j, static_cast<ProcessorParameter::UuidIdentifiableObject &> (p));
  j.at (ProcessorParameter::kUniqueIdKey).get_to (p.unique_id_);
  j.at (ProcessorParameter::kRangeKey).get_to (p.range_);
  j.at (ProcessorParameter::kLabelKey).get_to (p.label_);
  if (j.contains (ProcessorParameter::kSymbolKey))
    j.at (ProcessorParameter::kSymbolKey).get_to (p.symbol_);
  if (j.contains (ProcessorParameter::kDescriptionKey))
    {
      p.description_ = utils::Utf8String::from_utf8_encoded_string (
        j.at (ProcessorParameter::kDescriptionKey).get<std::string> ());
    }
  if (j.contains (ProcessorParameter::kGroupPathKey))
    j.at (ProcessorParameter::kGroupPathKey).get_to (p.group_path_);
  float base_val{};
  j.at (ProcessorParameter::kBaseValueKey).get_to (base_val);
  p.base_value_.store (base_val);
  p.last_reported_value_ = base_val;
  if (j.contains (ProcessorParameter::kAutomatableKey))
    j.at (ProcessorParameter::kAutomatableKey).get_to (p.automatable_);
  if (j.contains (ProcessorParameter::kHiddenKey))
    j.at (ProcessorParameter::kHiddenKey).get_to (p.hidden_);
  j.at (ProcessorParameter::kModulationSourcePortIdKey)
    .get_to (p.modulation_input_uuid_);
}
} // namespace zrythm::dsp
