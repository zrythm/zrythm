// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <memory>
#include <utility>
#include <variant>

#include "dsp/graph.h"
#include "dsp/graph_node.h"
#include "dsp/parameter.h"
#include "dsp/port_all.h"
#include "dsp/processor_base.h"
#include "dsp/tempo_map.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"
#include "utils/units.h"

#include "helpers/graph_wiring.h"

#include "unit/dsp/graph_helpers.h"
#include <gtest/gtest.h>

namespace zrythm::dsp::graph
{

class GraphWiringTest : public ::testing::Test
{
protected:
  static constexpr auto sample_rate_ = units::sample_rate (48000);
  static constexpr auto block_length_ = units::samples (64);

  void SetUp () override
  {
    registry_ = std::make_unique<utils::ObjectRegistry> ();
    mock_transport_ = std::make_unique<graph_test::MockTransport> ();
    tempo_map_ = std::make_unique<dsp::TempoMap> (sample_rate_);
  }

  static dsp::graph::ProcessBlockInfo whole_block ()
  {
    return dsp::graph::ProcessBlockInfo::from_position_and_nframes (
      units::samples (0), block_length_);
  }

  /** Creates a prepared port that no processor owns. */
  template <typename PortT, typename... Args>
  PortT * make_port (Args &&... args)
  {
    const auto ref =
      utils::create_object<PortT> (*registry_, std::forward<Args> (args)...);
    port_refs_.push_back (ref.as_untyped ());
    auto * port = ref.get ();
    port->prepare_for_processing (sample_rate_, block_length_);
    return port;
  }

  dsp::AudioPort * make_audio_port (const char8_t * label, dsp::PortFlow flow)
  {
    return make_port<dsp::AudioPort> (
      label, flow, dsp::SpeakerArrangement::mono ());
  }

  std::unique_ptr<utils::ObjectRegistry> registry_;
  /** Keeps the ports made by make_port() alive until the test ends. */
  std::vector<utils::UuidReference>          port_refs_;
  std::unique_ptr<graph_test::MockTransport> mock_transport_;
  std::unique_ptr<dsp::TempoMap>             tempo_map_;
};

TEST_F (GraphWiringTest, SourcesKeepTheirEdgeConfigurations)
{
  auto * first = make_audio_port (u8"First", dsp::PortFlow::Output);
  auto * second = make_audio_port (u8"Second", dsp::PortFlow::Output);
  auto * dest = make_audio_port (u8"Dest", dsp::PortFlow::Input);

  dsp::graph::Graph graph;
  graph.connect (
    *graph.add_node_for_processable (*first),
    *graph.add_node_for_processable (*dest),
    dsp::graph::ConnectionConfig{ .multiplier_ = 0.5f });
  graph.connect (
    *graph.add_node_for_processable (*second),
    *graph.add_node_for_processable (*dest),
    dsp::graph::ConnectionConfig{ .enabled_ = false });
  const auto finalized = std::move (graph).finalize ();

  const auto &wiring = test_helpers::wiring_of (finalized, *dest);
  const auto  sources = wiring.sources<dsp::AudioPort> ();
  ASSERT_EQ (sources.size (), 2u);
  EXPECT_EQ (sources[0].port, first);
  EXPECT_FLOAT_EQ (sources[0].config.multiplier_, 0.5f);
  EXPECT_TRUE (sources[0].config.enabled_);
  EXPECT_EQ (sources[1].port, second);
  EXPECT_FALSE (sources[1].config.enabled_);
  EXPECT_TRUE (wiring.sources<dsp::CVPort> ().empty ());
  EXPECT_TRUE (wiring.sources<dsp::MidiPort> ().empty ());
  EXPECT_EQ (wiring.init_refcount_, 2);
  EXPECT_EQ (wiring.refcount_.load (), 2);
}

TEST_F (GraphWiringTest, TwoGraphsGiveOnePortDifferentRecords)
{
  auto * first = make_audio_port (u8"First", dsp::PortFlow::Output);
  auto * second = make_audio_port (u8"Second", dsp::PortFlow::Output);
  auto * dest = make_audio_port (u8"Dest", dsp::PortFlow::Input);
  std::ranges::fill_n (
    first->buffers ()->getWritePointer (0), first->buffers ()->getNumSamples (),
    1.f);
  std::ranges::fill_n (
    second->buffers ()->getWritePointer (0),
    second->buffers ()->getNumSamples (), 0.25f);

  const auto graph_with_first =
    test_helpers::make_graph_with_edge (*first, *dest);
  const auto graph_with_second =
    test_helpers::make_graph_with_edge (*second, *dest);

  const auto &first_wiring = test_helpers::wiring_of (graph_with_first, *dest);
  const auto &second_wiring = test_helpers::wiring_of (graph_with_second, *dest);
  ASSERT_EQ (first_wiring.sources<dsp::AudioPort> ().size (), 1u);
  EXPECT_EQ (first_wiring.sources<dsp::AudioPort> ()[0].port, first);
  ASSERT_EQ (second_wiring.sources<dsp::AudioPort> ().size (), 1u);
  EXPECT_EQ (second_wiring.sources<dsp::AudioPort> ()[0].port, second);

  // each record reads its own source
  dest->buffers ()->clear ();
  dest->process_block (
    first_wiring, whole_block (), *mock_transport_, *tempo_map_);
  EXPECT_FLOAT_EQ (dest->buffers ()->getSample (0, 0), 1.f);

  dest->buffers ()->clear ();
  dest->process_block (
    second_wiring, whole_block (), *mock_transport_, *tempo_map_);
  EXPECT_FLOAT_EQ (dest->buffers ()->getSample (0, 0), 0.25f);
}

TEST_F (GraphWiringTest, ProcessorRecordHoldsItsPortsAndParameters)
{
  dsp::ProcessorBase processor (*registry_, u8"Test");
  auto               in_ref = utils::create_object<dsp::AudioPort> (
    *registry_, u8"In", dsp::PortFlow::Input, dsp::SpeakerArrangement::mono ());
  auto out_ref = utils::create_object<dsp::AudioPort> (
    *registry_, u8"Out", dsp::PortFlow::Output,
    dsp::SpeakerArrangement::mono ());
  processor.add_input_port (in_ref);
  processor.add_output_port (out_ref);
  auto param_ref = utils::create_object<dsp::ProcessorParameter> (
    *registry_, *registry_, dsp::ProcessorParameter::UniqueId (u8"param"),
    dsp::ParameterRange{ dsp::ParameterRange::Type::Linear, 0.f, 1.f, 0.f, 0.5f },
    u8"Param");
  processor.add_parameter (param_ref);

  auto * in_port = in_ref.get ();
  auto * out_port = out_ref.get ();
  auto * param = param_ref.get ();
  auto * mod_port =
    param->get_modulation_input_port_ref ().get_object_as<dsp::CVPort> ();
  mod_port->set_detached (false);
  auto * audio_source = make_audio_port (u8"Source", dsp::PortFlow::Output);
  auto * cv_source =
    make_port<dsp::CVPort> (u8"CV Source", dsp::PortFlow::Output);

  const auto finalized = test_helpers::make_processor_graph (
    processor,
    std::array{
      test_helpers::Edge{ .source = *audio_source, .destination = *in_port },
      test_helpers::Edge{
                         .source = *cv_source,
                         .destination = *mod_port,
                         .config = dsp::graph::ConnectionConfig{ .multiplier_ = 0.5f } }
  });

  const auto &wiring = test_helpers::wiring_of (finalized, processor);
  ASSERT_EQ (wiring.inputs ().size (), 1u);
  EXPECT_EQ (std::get<dsp::AudioPort *> (wiring.inputs ()[0].port), in_port);
  EXPECT_EQ (
    wiring.inputs ()[0].wiring, &test_helpers::wiring_of (finalized, *in_port));
  ASSERT_EQ (wiring.outputs ().size (), 1u);
  EXPECT_EQ (std::get<dsp::AudioPort *> (wiring.outputs ()[0]), out_port);

  ASSERT_EQ (wiring.parameters ().size (), 1u);
  EXPECT_EQ (wiring.parameters ()[0].parameter, param);
  const auto * mod_input = wiring.parameters ()[0].modulation_input;
  ASSERT_NE (mod_input, nullptr);
  const auto mod_sources = mod_input->sources<dsp::CVPort> ();
  ASSERT_EQ (mod_sources.size (), 1u);
  EXPECT_EQ (mod_sources[0].port, cv_source);
  EXPECT_FLOAT_EQ (mod_sources[0].config.multiplier_, 0.5f);

  // the sources of an input port are reachable from the processor's record
  const auto in_sources = wiring.input_sources<dsp::AudioPort> (*in_port);
  ASSERT_EQ (in_sources.size (), 1u);
  EXPECT_EQ (in_sources[0].port, audio_source);
  EXPECT_TRUE (wiring.input_sources<dsp::AudioPort> (*out_port).empty ());
  EXPECT_TRUE (wiring.input_sources<dsp::CVPort> (*mod_port).empty ());
}

TEST_F (GraphWiringTest, DetachedModulationInputIsNotInTheRecord)
{
  dsp::ProcessorBase processor (*registry_, u8"Test");
  auto               param_ref = utils::create_object<dsp::ProcessorParameter> (
    *registry_, *registry_, dsp::ProcessorParameter::UniqueId (u8"param"),
    dsp::ParameterRange{ dsp::ParameterRange::Type::Linear, 0.f, 1.f, 0.f, 0.5f },
    u8"Param");
  processor.add_parameter (param_ref);
  auto * param = param_ref.get ();
  auto * mod_port =
    param->get_modulation_input_port_ref ().get_object_as<dsp::CVPort> ();
  ASSERT_TRUE (mod_port->detached ());

  const auto graph = test_helpers::make_processor_graph (processor);

  EXPECT_EQ (graph.nodes ().size (), 1u);
  const auto &wiring = test_helpers::wiring_of (graph, processor);
  ASSERT_EQ (wiring.parameters ().size (), 1u);
  EXPECT_EQ (wiring.parameters ()[0].parameter, param);
  EXPECT_EQ (wiring.parameters ()[0].modulation_input, nullptr);
}

// A parameter reference that does not resolve keeps its position in the
// record, and processing skips it
TEST_F (GraphWiringTest, UnresolvedParameterReferenceKeepsItsPosition)
{
  dsp::ProcessorBase processor (*registry_, u8"Test");
  // A reference that resolves to nothing, as one whose object was removed
  // from the registry
  dsp::ProcessorParameterUuidReference unresolved_ref (*registry_);
  auto resolved_ref = utils::create_object<dsp::ProcessorParameter> (
    *registry_, *registry_, dsp::ProcessorParameter::UniqueId (u8"param"),
    dsp::ParameterRange{ dsp::ParameterRange::Type::Linear, 0.f, 1.f, 0.f, 0.5f },
    u8"Param");
  processor.add_parameter (unresolved_ref);
  processor.add_parameter (resolved_ref);

  const auto graph = test_helpers::make_processor_graph (processor);

  const auto &wiring = test_helpers::wiring_of (graph, processor);
  ASSERT_EQ (wiring.parameters ().size (), 2u);
  EXPECT_EQ (wiring.parameters ()[0].parameter, nullptr);
  EXPECT_EQ (wiring.parameters ()[1].parameter, resolved_ref.get ());

  processor.prepare_for_processing (sample_rate_, block_length_);
  processor.process_block (
    wiring, whole_block (), *mock_transport_, *tempo_map_);
}

TEST_F (GraphWiringTest, ParameterReadsModulationSourcesFromTheProcessorRecord)
{
  dsp::ProcessorBase processor (*registry_, u8"Test");
  auto               param_ref = utils::create_object<dsp::ProcessorParameter> (
    *registry_, *registry_, dsp::ProcessorParameter::UniqueId (u8"param"),
    dsp::ParameterRange{ dsp::ParameterRange::Type::Linear, 0.f, 1.f, 0.f, 0.5f },
    u8"Param");
  processor.add_parameter (param_ref);
  auto * param = param_ref.get ();
  auto * mod_port =
    param->get_modulation_input_port_ref ().get_object_as<dsp::CVPort> ();
  mod_port->set_detached (false);
  auto * cv_source =
    make_port<dsp::CVPort> (u8"CV Source", dsp::PortFlow::Output);

  const auto finalized = test_helpers::make_processor_graph_with_sources (
    processor, *mod_port, *cv_source);

  processor.prepare_for_processing (sample_rate_, block_length_);
  param->setBaseValue (0.5f);
  std::ranges::fill (cv_source->buf_, 0.4f);

  processor.process_block (
    test_helpers::wiring_of (finalized, processor), whole_block (),
    *mock_transport_, *tempo_map_);

  EXPECT_FLOAT_EQ (param->currentValue (), 0.9f);
}

} // namespace zrythm::dsp::graph
