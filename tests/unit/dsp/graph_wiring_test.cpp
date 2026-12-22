// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <memory>
#include <ranges>
#include <span>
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
    object_refs_.push_back (ref.as_untyped ());
    auto * port = ref.get ();
    port->prepare_for_processing (sample_rate_, block_length_);
    return port;
  }

  dsp::AudioPort * make_audio_port (const char8_t * label, dsp::PortFlow flow)
  {
    return make_port<dsp::AudioPort> (
      label, flow, dsp::SpeakerArrangement::mono ());
  }

  /**
   * @brief Creates a linear parameter whose default value is 0.5 and keeps
   * it alive until the test ends.
   */
  dsp::ProcessorParameterUuidReference
  make_parameter (const char8_t * unique_id)
  {
    auto ref = utils::create_object<dsp::ProcessorParameter> (
      *registry_, *registry_, dsp::ProcessorParameter::UniqueId (unique_id),
      dsp::ParameterRange{
        dsp::ParameterRange::Type::Linear, 0.f, 1.f, 0.f, 0.5f },
      unique_id);
    object_refs_.push_back (ref.as_untyped ());
    return ref;
  }

  std::unique_ptr<utils::ObjectRegistry> registry_;
  /** Keeps the ports and parameters the fixture makes alive until the
   * test ends. */
  std::vector<utils::UuidReference>          object_refs_;
  std::unique_ptr<graph_test::MockTransport> mock_transport_;
  std::unique_ptr<dsp::TempoMap>             tempo_map_;
};

/**
 * @brief A processor that stores the parameter changes of its last
 * process_block() in a fixed storage: a process call allocates nothing.
 */
class ChangeCapturingProcessor : public dsp::ProcessorBase
{
public:
  using ProcessorBase::ProcessorBase;

  std::span<const dsp::graph::NodeWiring::ParameterChange>
  changes_seen () const noexcept
  {
    return std::span (changes_).first (change_count_);
  }

protected:
  void custom_process_block (
    const dsp::graph::NodeWiring &wiring,
    dsp::graph::ProcessBlockInfo,
    const dsp::ITransport &,
    const dsp::TempoMap &) noexcept override
  {
    const auto changes = wiring.parameter_changes ();
    change_count_ = (std::min) (changes.size (), changes_.size ());
    std::ranges::copy (changes.first (change_count_), changes_.begin ());
  }

private:
  /** The parameter changes a node of these tests gets, at most. */
  static constexpr std::size_t kMaxChanges = 16;
  std::array<dsp::graph::NodeWiring::ParameterChange, kMaxChanges> changes_{};
  std::size_t change_count_{};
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

// A parameter whose value equals the base value it starts with is not in
// the list, and the list is empty outside a cycle
TEST_F (
  GraphWiringTest,
  ParameterChangesAreEmptyOnTheFirstCycleOfAnUntouchedParameter)
{
  ChangeCapturingProcessor processor (*registry_, u8"Test");
  processor.add_parameter (make_parameter (u8"test-param"));
  processor.prepare_for_processing (sample_rate_, block_length_);
  const auto  graph = test_helpers::make_processor_graph (processor);
  const auto &wiring = test_helpers::wiring_of (graph, processor);

  EXPECT_TRUE (wiring.parameter_changes ().empty ());

  processor.process_block (
    wiring, whole_block (), *mock_transport_, *tempo_map_);

  EXPECT_TRUE (processor.changes_seen ().empty ());
  EXPECT_TRUE (wiring.parameter_changes ().empty ());
}

// A parameter whose value stays the same is not in the list of the next
// cycle
TEST_F (GraphWiringTest, ParameterChangesSkipUnchangedParameters)
{
  ChangeCapturingProcessor processor (*registry_, u8"Test");
  processor.add_parameter (make_parameter (u8"test-param"));
  processor.prepare_for_processing (sample_rate_, block_length_);
  const auto  graph = test_helpers::make_processor_graph (processor);
  const auto &wiring = test_helpers::wiring_of (graph, processor);

  for (const auto _ : std::views::iota (0, 2))
    {
      processor.process_block (
        wiring, whole_block (), *mock_transport_, *tempo_map_);
      EXPECT_TRUE (processor.changes_seen ().empty ());
    }
}

// The cycle after an edit holds a change for the edited parameter, with
// its position, its modulated value and the parameter
TEST_F (GraphWiringTest, ParameterChangesReportAParameterEdit)
{
  ChangeCapturingProcessor processor (*registry_, u8"Test");
  auto                     param_ref = make_parameter (u8"test-param");
  processor.add_parameter (param_ref);
  processor.prepare_for_processing (sample_rate_, block_length_);
  const auto  graph = test_helpers::make_processor_graph (processor);
  const auto &wiring = test_helpers::wiring_of (graph, processor);

  processor.process_block (
    wiring, whole_block (), *mock_transport_, *tempo_map_);
  EXPECT_TRUE (processor.changes_seen ().empty ());

  param_ref.get ()->setBaseValue (0.8f);
  processor.process_block (
    wiring, whole_block (), *mock_transport_, *tempo_map_);

  ASSERT_EQ (processor.changes_seen ().size (), 1u);
  EXPECT_EQ (processor.changes_seen ()[0].index, 0u);
  EXPECT_FLOAT_EQ (processor.changes_seen ()[0].modulated_value, 0.8f);
  EXPECT_EQ (processor.changes_seen ()[0].param, param_ref.get ());
}

// An edit made after the finalize of a graph is reported by the first
// cycle on that graph
TEST_F (GraphWiringTest, ParameterChangesReportAnEditMadeAfterTheFinalize)
{
  ChangeCapturingProcessor processor (*registry_, u8"Test");
  auto                     param_ref = make_parameter (u8"test-param");
  processor.add_parameter (param_ref);
  processor.prepare_for_processing (sample_rate_, block_length_);
  const auto  graph = test_helpers::make_processor_graph (processor);
  const auto &wiring = test_helpers::wiring_of (graph, processor);

  param_ref.get ()->setBaseValue (0.8f);
  processor.process_block (
    wiring, whole_block (), *mock_transport_, *tempo_map_);

  ASSERT_EQ (processor.changes_seen ().size (), 1u);
  EXPECT_FLOAT_EQ (processor.changes_seen ()[0].modulated_value, 0.8f);
}

// An edit made between the finalize of two graphs of one processor is
// reported by the first cycle on the second graph
TEST_F (GraphWiringTest, ParameterChangesKeepAPendingEditAcrossGraphGenerations)
{
  ChangeCapturingProcessor processor (*registry_, u8"Test");
  auto                     param_ref = make_parameter (u8"test-param");
  processor.add_parameter (param_ref);
  processor.prepare_for_processing (sample_rate_, block_length_);
  const auto first_graph = test_helpers::make_processor_graph (processor);

  processor.process_block (
    test_helpers::wiring_of (first_graph, processor), whole_block (),
    *mock_transport_, *tempo_map_);
  EXPECT_TRUE (processor.changes_seen ().empty ());

  param_ref.get ()->setBaseValue (0.8f);
  const auto second_graph = test_helpers::make_processor_graph (processor);
  processor.process_block (
    test_helpers::wiring_of (second_graph, processor), whole_block (),
    *mock_transport_, *tempo_map_);

  ASSERT_EQ (processor.changes_seen ().size (), 1u);
  EXPECT_FLOAT_EQ (processor.changes_seen ()[0].modulated_value, 0.8f);
}

// Each edited parameter is in the list once, with its position
TEST_F (GraphWiringTest, ParameterChangesRecordEachChangedParameter)
{
  ChangeCapturingProcessor processor (*registry_, u8"Test");
  auto                     param1_ref = make_parameter (u8"param-a");
  auto                     param2_ref = make_parameter (u8"param-b");
  processor.add_parameter (param1_ref);
  processor.add_parameter (param2_ref);
  processor.prepare_for_processing (sample_rate_, block_length_);
  const auto  graph = test_helpers::make_processor_graph (processor);
  const auto &wiring = test_helpers::wiring_of (graph, processor);

  // An edit of the first parameter
  param1_ref.get ()->setBaseValue (0.25f);
  processor.process_block (
    wiring, whole_block (), *mock_transport_, *tempo_map_);
  ASSERT_EQ (processor.changes_seen ().size (), 1u);
  EXPECT_EQ (processor.changes_seen ()[0].index, 0u);
  EXPECT_EQ (processor.changes_seen ()[0].param, param1_ref.get ());

  // An edit of both parameters
  param1_ref.get ()->setBaseValue (0.2f);
  param2_ref.get ()->setBaseValue (0.7f);
  processor.process_block (
    wiring, whole_block (), *mock_transport_, *tempo_map_);
  ASSERT_EQ (processor.changes_seen ().size (), 2u);
  EXPECT_EQ (processor.changes_seen ()[0].index, 0u);
  EXPECT_FLOAT_EQ (processor.changes_seen ()[0].modulated_value, 0.2f);
  EXPECT_EQ (processor.changes_seen ()[1].index, 1u);
  EXPECT_FLOAT_EQ (processor.changes_seen ()[1].modulated_value, 0.7f);
}

// Each graph of a processor reports an edit in the cycle that processes
// it, once
TEST_F (GraphWiringTest, ParameterChangesAreHeldByTheGenerationThatProcesses)
{
  ChangeCapturingProcessor processor (*registry_, u8"Test");
  auto                     param_ref = make_parameter (u8"test-param");
  processor.add_parameter (param_ref);
  processor.prepare_for_processing (sample_rate_, block_length_);
  const auto  first_graph = test_helpers::make_processor_graph (processor);
  const auto  second_graph = test_helpers::make_processor_graph (processor);
  const auto &first_wiring = test_helpers::wiring_of (first_graph, processor);
  const auto &second_wiring = test_helpers::wiring_of (second_graph, processor);

  param_ref.get ()->setBaseValue (0.8f);
  processor.process_block (
    second_wiring, whole_block (), *mock_transport_, *tempo_map_);
  ASSERT_EQ (processor.changes_seen ().size (), 1u);
  EXPECT_FLOAT_EQ (processor.changes_seen ()[0].modulated_value, 0.8f);

  // The other graph reports nothing new for the same value
  processor.process_block (
    first_wiring, whole_block (), *mock_transport_, *tempo_map_);
  EXPECT_TRUE (processor.changes_seen ().empty ());

  param_ref.get ()->setBaseValue (0.3f);
  processor.process_block (
    first_wiring, whole_block (), *mock_transport_, *tempo_map_);
  ASSERT_EQ (processor.changes_seen ().size (), 1u);
  EXPECT_FLOAT_EQ (processor.changes_seen ()[0].modulated_value, 0.3f);
}

// The record of a copy holds the parameter changes of a cycle on the copy
TEST_F (GraphWiringTest, CopyRecordsParameterChanges)
{
  ChangeCapturingProcessor processor (*registry_, u8"Test");
  auto                     param_ref = make_parameter (u8"test-param");
  processor.add_parameter (param_ref);
  processor.prepare_for_processing (sample_rate_, block_length_);
  auto        graph = test_helpers::make_processor_graph (processor);
  const auto  copy = graph.clone ();
  const auto &wiring = test_helpers::wiring_of (copy, processor);

  EXPECT_TRUE (wiring.parameter_changes ().empty ());

  param_ref.get ()->setBaseValue (0.8f);
  processor.process_block (
    wiring, whole_block (), *mock_transport_, *tempo_map_);

  ASSERT_EQ (processor.changes_seen ().size (), 1u);
  EXPECT_EQ (processor.changes_seen ()[0].index, 0u);
  EXPECT_FLOAT_EQ (processor.changes_seen ()[0].modulated_value, 0.8f);
  EXPECT_EQ (processor.changes_seen ()[0].param, param_ref.get ());
}

// A copy has the same processables, edges and records, and its records
// refer to the nodes of the copy
TEST_F (GraphWiringTest, CopyHasTheSameRecordsAndRefersToItsOwnNodes)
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

  auto graph = test_helpers::make_processor_graph (
    processor,
    std::array{
      test_helpers::Edge{ .source = *audio_source, .destination = *in_port },
      test_helpers::Edge{
                         .source = *cv_source,
                         .destination = *mod_port,
                         .config = dsp::graph::ConnectionConfig{ .multiplier_ = 0.5f } }
  });

  // A cycle counted the node of the input port down
  test_helpers::wiring_of (graph, *in_port).refcount_.fetch_sub (1);

  const auto copy = graph.clone ();

  // The same processables, in the same order, each in a new node with
  // the same edges
  ASSERT_EQ (copy.nodes ().size (), graph.nodes ().size ());
  for (const auto i : std::views::iota (0uz, graph.nodes ().size ()))
    {
      const auto &node = *graph.nodes ()[i];
      const auto &copied = *copy.nodes ()[i];
      EXPECT_NE (&copied, &node);
      EXPECT_EQ (copied.get_id (), node.get_id ());
      EXPECT_EQ (&copied.get_processable (), &node.get_processable ());
      // A copied node counts the same incoming edges, and starts a cycle
      // at that count
      EXPECT_EQ (copied.wiring ().init_refcount_, node.wiring ().init_refcount_);
      EXPECT_EQ (
        copied.wiring ().refcount_.load (), node.wiring ().init_refcount_);
      ASSERT_EQ (copied.feeds ().size (), node.feeds ().size ());
      for (
        const auto &[feed, copied_feed] :
        std::views::zip (node.feeds (), copied.feeds ()))
        {
          EXPECT_EQ (
            &copied_feed.get ().get_processable (),
            &feed.get ().get_processable ());
        }
      ASSERT_EQ (copied.depends ().size (), node.depends ().size ());
      for (
        const auto &[depend, copied_depend] :
        std::views::zip (node.depends (), copied.depends ()))
        {
          EXPECT_EQ (
            &copied_depend.get ().get_processable (),
            &depend.get ().get_processable ());
        }
    }

  // The record of the processor refers to the records of the copy
  const auto &wiring = test_helpers::wiring_of (copy, processor);
  ASSERT_EQ (wiring.inputs ().size (), 1u);
  EXPECT_EQ (std::get<dsp::AudioPort *> (wiring.inputs ()[0].port), in_port);
  EXPECT_EQ (
    wiring.inputs ()[0].wiring, &test_helpers::wiring_of (copy, *in_port));
  EXPECT_NE (
    wiring.inputs ()[0].wiring, &test_helpers::wiring_of (graph, *in_port));
  ASSERT_EQ (wiring.outputs ().size (), 1u);
  EXPECT_EQ (std::get<dsp::AudioPort *> (wiring.outputs ()[0]), out_port);

  ASSERT_EQ (wiring.parameters ().size (), 1u);
  EXPECT_EQ (wiring.parameters ()[0].parameter, param);
  const auto * mod_input = wiring.parameters ()[0].modulation_input;
  ASSERT_NE (mod_input, nullptr);
  EXPECT_EQ (mod_input, &test_helpers::wiring_of (copy, *mod_port));
  const auto mod_sources = mod_input->sources<dsp::CVPort> ();
  ASSERT_EQ (mod_sources.size (), 1u);
  EXPECT_EQ (mod_sources[0].port, cv_source);
  EXPECT_FLOAT_EQ (mod_sources[0].config.multiplier_, 0.5f);

  // The sources of an input port keep their configuration
  const auto in_sources = wiring.input_sources<dsp::AudioPort> (*in_port);
  ASSERT_EQ (in_sources.size (), 1u);
  EXPECT_EQ (in_sources[0].port, audio_source);
  EXPECT_TRUE (in_sources[0].config.enabled_);

  // The trigger and terminal nodes are nodes of the copy
  const auto same_processables = [] (const auto &nodes, const auto &copied) {
    ASSERT_EQ (copied.size (), nodes.size ());
    for (const auto &[node, copied_node] : std::views::zip (nodes, copied))
      {
        EXPECT_EQ (
          &copied_node.get ().get_processable (),
          &node.get ().get_processable ());
      }
  };
  same_processables (graph.trigger_nodes (), copy.trigger_nodes ());
  same_processables (graph.terminal_nodes (), copy.terminal_nodes ());
}

// The copy keeps the skip flag of a node
TEST_F (GraphWiringTest, CopyKeepsTheSkipFlagOfANode)
{
  ON_CALL (*mock_transport_, play_state ())
    .WillByDefault (testing::Return (dsp::ITransport::PlayState::Paused));
  ON_CALL (*mock_transport_, playhead_position_in_audio_thread ())
    .WillByDefault (testing::Return (units::samples (0)));
  ON_CALL (*mock_transport_, loop_enabled ())
    .WillByDefault (testing::Return (false));

  graph_test::MockProcessable source;
  graph_test::MockProcessable dest;
  auto graph = test_helpers::make_graph_with_edge (source, dest);
  test_helpers::node_of (graph, source).set_skip_processing (true);

  const auto copy = graph.clone ();

  EXPECT_CALL (
    source, process_block (testing::_, testing::_, testing::_, testing::_))
    .Times (0);
  EXPECT_CALL (
    dest, process_block (testing::_, testing::_, testing::_, testing::_))
    .Times (1);
  for (const auto &node : copy.nodes ())
    {
      node->process (
        whole_block (), units::samples (0), *mock_transport_, *tempo_map_);
    }
}

// A copy has its own initial processor as its trigger node
TEST_F (GraphWiringTest, CopyHasItsOwnInitialProcessor)
{
  graph_test::MockProcessable dest;
  Graph                       graph;
  auto *                      initial_node = graph.add_initial_processor ();
  auto * initial_processor = &initial_node->get_processable ();
  graph.connect (*initial_node, *graph.add_node_for_processable (dest));
  auto finalized = std::move (graph).finalize ();

  const auto copy = finalized.clone ();

  ASSERT_EQ (copy.trigger_nodes ().size (), 1u);
  const auto &copy_initial_node = copy.trigger_nodes ().front ().get ();
  const auto &copy_initial_processor = copy_initial_node.get_processable ();
  EXPECT_NE (&copy_initial_processor, initial_processor);
  EXPECT_NE (
    dynamic_cast<const InitialProcessor *> (&copy_initial_processor), nullptr);
  // It feeds the same node as the one of the original graph
  ASSERT_EQ (copy_initial_node.feeds ().size (), 1u);
  EXPECT_EQ (
    &copy_initial_node.feeds ().front ().get ().get_processable (), &dest);
}

} // namespace zrythm::dsp::graph
