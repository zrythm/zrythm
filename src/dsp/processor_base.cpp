// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <unordered_map>

#include "dsp/processor_base.h"
#include "utils/float_ranges.h"
#include "utils/logger.h"
#include "utils/raii_utils.h"
#include "utils/views.h"

#include <nlohmann/json.hpp>

namespace zrythm::dsp
{

namespace
{

/**
 * @brief The modulation input port of @p param when it has a node in a
 * graph of its processor, else null.
 *
 * A detached port has no node.
 */
dsp::Port *
get_modulation_input_in_graph (const dsp::ProcessorParameter &param)
{
  auto * mod_port = param.get_modulation_input_port_ref ().get ();
  return mod_port != nullptr && !mod_port->detached () ? mod_port : nullptr;
}

} // namespace

void
ProcessorBase::ParameterChangeTracker::prepare (
  std::span<const graph::NodeWiring::Parameter> params)
{
  std::unordered_map<dsp::ProcessorParameter *, float> prev_by_param;
  prev_by_param.reserve (prev_values_.size ());
  for (const auto &prev : prev_values_)
    prev_by_param.emplace (prev.param, prev.modulated_value);

  prev_values_.clear ();
  prev_values_.reserve (params.size ());
  for (const auto &param : params)
    {
      // An entry with a null parameter only keeps the position of a
      // reference that does not resolve
      float modulated_value = 0.f;
      if (param.parameter != nullptr)
        {
          const auto it = prev_by_param.find (param.parameter);
          // No automation/modulation has been applied yet, so the base value
          // is the effective current value (currentValue() is only updated
          // during process())
          modulated_value =
            it != prev_by_param.end ()
              ? it->second
              : param.parameter->baseValue ();
        }
      prev_values_.push_back (
        { .param = param.parameter, .modulated_value = modulated_value });
    }
  changes_.clear ();
  changes_.reserve (params.size ());
}

ProcessorBase::ProcessorBase (
  utils::IObjectRegistry &registry,
  utils::Utf8String       name,
  QObject *               parent)
    : UuidIdentifiableObject (parent), registry_ (registry),
      name_ (std::move (name))
{
}

void
ProcessorBase::set_name (const utils::Utf8String &name)
{
  name_ = name;
}

dsp::Port::FullDesignationProvider
ProcessorBase::designation_provider_for_ports () const
{
  return [this] (const Port &port) -> utils::Utf8String {
    return name_ + u8"/" + port.get_label ();
  };
}

void
ProcessorBase::add_input_port (const dsp::PortUuidReference &uuid)
{
  if (auto * port = uuid.get ())
    port->set_full_designation_provider (designation_provider_for_ports ());
  input_ports_.push_back (uuid);
}

void
ProcessorBase::add_output_port (const dsp::PortUuidReference &uuid)
{
  if (auto * port = uuid.get ())
    port->set_full_designation_provider (designation_provider_for_ports ());
  output_ports_.push_back (uuid);
}

void
ProcessorBase::add_parameter (const dsp::ProcessorParameterUuidReference &uuid)
{
  params_.push_back (uuid);
  Q_EMIT parameterAdded (uuid.get ());
}

void
ProcessorBase::prepare_for_processing_impl (
  units::sample_rate_t sample_rate,
  units::sample_u32_t  max_block_length)
{
  processing_caches_ = std::make_unique<BaseProcessingCache> ();
  processing_caches_->sample_rate_ = sample_rate;
  processing_caches_->max_block_length_ = max_block_length;

  for (const auto &in_ref : get_attached_input_ports ())
    {
      in_ref->prepare_for_processing (sample_rate, max_block_length);
    }
  for (const auto &out_ref : get_attached_output_ports ())
    {
      out_ref->prepare_for_processing (sample_rate, max_block_length);
    }

  custom_prepare_for_processing (sample_rate, max_block_length);
}

void
ProcessorBase::complete_wiring (
  graph::NodeWiring  &wiring,
  const graph::Graph &graph)
{
  // The wiring of the node of the port, or null if the port has no node.
  const auto wiring_of = [&graph] (const dsp::Port &port) {
    auto * node = graph.find_node_for_processable (port);
    assert (node != nullptr);
    return node != nullptr ? &node->wiring () : nullptr;
  };
  const auto to_variant = [] (dsp::Port * port) {
    return utils::convert_to_variant_qobj<dsp::PortPtrVariant> (port);
  };

  for (const auto &in_ref : get_attached_input_ports ())
    {
      auto * port = in_ref.get ();
      wiring.add_input (to_variant (port), wiring_of (*port));
    }
  for (const auto &out_ref : get_attached_output_ports ())
    {
      wiring.add_output (to_variant (out_ref.get ()));
    }
  for (const auto &param_ref : params_)
    {
      // A reference that does not resolve keeps its entry, so that the
      // positions stay parallel to get_parameters()
      auto * param = param_ref.get ();
      if (param == nullptr)
        {
          z_warning (
            "A parameter reference of '{}' does not resolve", name_.view ());
        }
      const auto * mod_port =
        param != nullptr ? get_modulation_input_in_graph (*param) : nullptr;
      wiring.add_parameter (
        param, mod_port != nullptr ? wiring_of (*mod_port) : nullptr);
    }

  change_tracker_.prepare (wiring.parameters ());
}

void
ProcessorBase::release_resources ()
{
  const auto release_all = [] (const auto &port_refs) {
    for (const auto &port_ref : port_refs)
      {
        port_ref.get ()->release_resources ();
      }
  };
  release_all (input_ports_);
  release_all (output_ports_);

  custom_release_resources ();

  processing_caches_.reset ();
}

void
ProcessorBase::process_block (
  const graph::NodeWiring     &wiring,
  dsp::graph::ProcessBlockInfo time_nfo,
  const dsp::ITransport       &transport,
  const dsp::TempoMap         &tempo_map) noexcept
{
  if (processing_caches_ == nullptr)
    {
      z_warning (
        "processing_caches_ is null — prepare_for_processing() not called?");
      assert (false);
      return;
    }

  // correct invalid time info
  if (
    time_nfo.buffer_offset_ + time_nfo.nframes_
    > processing_caches_->max_block_length_) [[unlikely]]
    {
      auto local_offset = time_nfo.buffer_offset_;
      auto nframes = time_nfo.nframes_;
      if (local_offset >= processing_caches_->max_block_length_)
        {
          local_offset = units::samples (0);
          nframes = units::samples (0);
        }
      else
        nframes = processing_caches_->max_block_length_ - local_offset;

      time_nfo.buffer_offset_ = local_offset;
      time_nfo.nframes_ = nframes;
    }

  // process all parameters first and detect changes
  const ScopedBool processing_guard (processing_caches_->is_processing_);
  for (const auto &[i, param] : utils::views::enumerate (wiring.parameters ()))
    {
      if (param.parameter == nullptr)
        continue;

      param.parameter->process (param, time_nfo, transport, tempo_map);
      change_tracker_.record_if_changed (i, param.parameter);
    }

  // clear output ports before processing
  for (const auto &out_var : wiring.outputs ())
    {
      std::visit (
        [&] (auto * out_port) {
          out_port->clear_buffer (
            time_nfo.buffer_offset_.in (units::samples),
            time_nfo.nframes_.in (units::samples));
        },
        out_var);
    }

  // do processor logic
  custom_process_block (wiring, time_nfo, transport, tempo_map);

  // clear changes for next cycle
  change_tracker_.clear ();

  // clear input ports for next cycle
  for (const auto &in_var : wiring.inputs ())
    {
      std::visit (
        [&] (auto * in_port) {
          in_port->clear_buffer (
            time_nfo.buffer_offset_.in (units::samples),
            time_nfo.nframes_.in (units::samples));
        },
        in_var.port);
    }
}

void
ProcessorBase::custom_process_block (
  const graph::NodeWiring     &wiring,
  dsp::graph::ProcessBlockInfo time_nfo,
  const dsp::ITransport       &transport,
  const dsp::TempoMap         &tempo_map) noexcept
{
  const auto in_ports = wiring.inputs ();
  const auto out_ports = wiring.outputs ();

  for (const auto &[in_var, out_var] : std::views::zip (in_ports, out_ports))
    {
      std::visit (
        [&] (auto * in_port, auto * out_port) {
          using InT = std::decay_t<decltype (in_port)>;
          using OutT = std::decay_t<decltype (out_port)>;
          if constexpr (
            std::is_same_v<InT, dsp::MidiPort *>
            && std::is_same_v<OutT, dsp::MidiPort *>)
            {
              dsp::midi_event::append_in_range (
                out_port->buffer_, in_port->buffer_,
                std::pair{
                  time_nfo.buffer_offset_,
                  time_nfo.buffer_offset_ + time_nfo.nframes_ });
            }
          else if constexpr (
            std::is_same_v<InT, dsp::AudioPort *>
            && std::is_same_v<OutT, dsp::AudioPort *>)
            {
              out_port->copy_source_rt (*in_port, time_nfo);
            }
          else if constexpr (
            std::is_same_v<InT, dsp::CVPort *>
            && std::is_same_v<OutT, dsp::CVPort *>)
            {
              const auto sub_offset =
                time_nfo.buffer_offset_.in (units::samples);
              const auto sub_nframes = time_nfo.nframes_.in (units::samples);
              utils::float_ranges::copy (
                std::span (out_port->buf_).subspan (sub_offset, sub_nframes),
                std::span (in_port->buf_).subspan (sub_offset, sub_nframes));
            }
        },
        in_var.port, out_var);
    }
}

void
ProcessorGraphBuilder::add_nodes (
  dsp::graph::Graph &graph,
  ProcessorBase     &processor)
{
  const auto add_node_for_processable = [&] (auto &processable) {
    return graph.add_node_for_processable (processable);
  };

  add_node_for_processable (processor);
  for (const auto &port_ref : processor.get_attached_input_ports ())
    {
      add_node_for_processable (*port_ref);
    }
  for (const auto &port_ref : processor.get_attached_output_ports ())
    {
      add_node_for_processable (*port_ref);
    }
  for (const auto &param_ref : processor.get_parameters ())
    {
      const auto * param = param_ref.get ();
      if (param == nullptr)
        continue;
      auto * mod_port = get_modulation_input_in_graph (*param);
      if (mod_port != nullptr)
        add_node_for_processable (*mod_port);
    }
}

void
ProcessorGraphBuilder::add_connections (
  dsp::graph::Graph &graph,
  ProcessorBase     &processor)
{
  auto * processor_node = graph.find_node_for_processable (processor);
  z_return_if_fail (processor_node);
  for (const auto &port_ref : processor.get_attached_input_ports ())
    {
      auto * port_node = graph.find_node_for_processable (*port_ref);
      z_return_if_fail (port_node);
      graph.connect (*port_node, *processor_node);
    }
  for (const auto &port_ref : processor.get_attached_output_ports ())
    {
      auto * port_node = graph.find_node_for_processable (*port_ref);
      z_return_if_fail (port_node);
      graph.connect (*processor_node, *port_node);
    }
  for (const auto &param_ref : processor.get_parameters ())
    {
      const auto * param = param_ref.get ();
      if (param == nullptr)
        continue;
      auto * mod_port = get_modulation_input_in_graph (*param);
      if (mod_port == nullptr)
        continue;
      auto * port_node = graph.find_node_for_processable (*mod_port);
      z_return_if_fail (port_node);
      graph.connect (*port_node, *processor_node);
    }
}

std::unordered_set<dsp::PortUuid>
ProcessorBase::get_all_port_ids () const
{
  std::unordered_set<dsp::PortUuid> ids;
  const auto                        add = [&ids] (const auto &port_refs) {
    for (const auto &port_ref : port_refs)
      {
        ids.insert (port_ref.id ());
      }
  };
  add (input_ports_);
  add (output_ports_);
  return ids;
}

void
to_json (nlohmann::json &j, const ProcessorBase &p)
{
  // j[ProcessorBase::kProcessorNameKey] = p.name_;
  j[ProcessorBase::kInputPortsKey] = p.input_ports_;
  j[ProcessorBase::kOutputPortsKey] = p.output_ports_;
  j[ProcessorBase::kParametersKey] = p.params_;
}
void
from_json (const nlohmann::json &j, ProcessorBase &p)
{
  // j.at (ProcessorBase::kProcessorNameKey).get_to (p.name_);
  p.input_ports_.clear ();
  for (const auto &input_port : j.at (ProcessorBase::kInputPortsKey))
    {
      auto port_ref = dsp::PortUuidReference{ p.registry_ };
      from_json (input_port, port_ref);
      p.input_ports_.emplace_back (std::move (port_ref));
    }
  p.output_ports_.clear ();
  for (const auto &output_port : j.at (ProcessorBase::kOutputPortsKey))
    {
      auto port_ref = dsp::PortUuidReference{ p.registry_ };
      from_json (output_port, port_ref);
      p.output_ports_.emplace_back (std::move (port_ref));
    }
  p.params_.clear ();
  for (const auto &param : j.at (ProcessorBase::kParametersKey))
    {
      auto param_ref = dsp::ProcessorParameterUuidReference{ p.registry_ };
      from_json (param, param_ref);
      p.params_.emplace_back (std::move (param_ref));
    }
}

ProcessorBase::~ProcessorBase () = default;

} // namespace zrythm::dsp
