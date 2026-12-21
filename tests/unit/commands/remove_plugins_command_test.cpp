// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "commands/remove_plugins_command.h"
#include "dsp/parameter.h"
#include "plugins/faust/faust_plugin.h"
#include "plugins/plugin_group.h"
#include "structure/project/port_connections_manager.h"
#include "structure/tracks/automation_tracklist.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"

#include "helpers/sidechain_test_plugin.h"

#include <gtest/gtest.h>

namespace zrythm::commands
{

class RemovePluginsCommandTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    group_ = std::make_unique<plugins::PluginGroup> (
      registry_, registry_, plugins::PluginGroup::DeviceGroupType::Audio,
      plugins::PluginGroup::ProcessingTypeHint::Parallel);

    atl_ = std::make_unique<structure::tracks::AutomationTracklist> (atl_deps_);
  }

  void TearDown () override
  {
    atl_.reset ();
    group_.reset ();
  }

  plugins::PluginUuidReference
  create_and_append_plugin (plugins::PluginGroup &grp)
  {
    auto ref = utils::create_object<plugins::FaustPlugin> (
      registry_, registry_, nullptr);
    grp.append_plugin (ref);
    return ref;
  }

  static auto get_plugin_id_at_index (const plugins::PluginGroup &grp, int idx)
  {
    return grp.element_at_idx (idx).value<plugins::Plugin *> ()->get_uuid ();
  }

  utils::ObjectRegistry                      registry_;
  structure::project::PortConnectionsManager connections_manager_;

  std::unique_ptr<plugins::PluginGroup> group_;

  dsp::TempoMap        tempo_map_{ units::sample_rate (44100) };
  dsp::TempoMapWrapper tempo_map_wrapper_{ tempo_map_ };
  structure::tracks::AutomationTrackHolder::Dependencies atl_deps_{
    .tempo_map_ = tempo_map_wrapper_,
    .registry_ = registry_,
  };

  std::unique_ptr<structure::tracks::AutomationTracklist> atl_;
};

// --- Basic removal ---

TEST_F (RemovePluginsCommandTest, RemoveSinglePlugin)
{
  auto ref = create_and_append_plugin (*group_);
  ASSERT_EQ (group_->rowCount (), 1);

  RemovePluginsCommand cmd (
    {
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref, .source_group = group_.get (), .source_atl = nullptr }
  },
    connections_manager_, registry_);

  cmd.redo ();
  EXPECT_EQ (group_->rowCount (), 0);

  cmd.undo ();
  ASSERT_EQ (group_->rowCount (), 1);
  EXPECT_EQ (get_plugin_id_at_index (*group_, 0), ref.id ());
}

TEST_F (RemovePluginsCommandTest, RemoveMultiplePlugins)
{
  auto ref0 = create_and_append_plugin (*group_);
  auto stay = create_and_append_plugin (*group_);
  auto ref2 = create_and_append_plugin (*group_);
  ASSERT_EQ (group_->rowCount (), 3);

  RemovePluginsCommand cmd (
    {
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref0, .source_group = group_.get (), .source_atl = nullptr },
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref2, .source_group = group_.get (), .source_atl = nullptr }
  },
    connections_manager_, registry_);

  cmd.redo ();
  ASSERT_EQ (group_->rowCount (), 1);
  EXPECT_EQ (get_plugin_id_at_index (*group_, 0), stay.id ());

  cmd.undo ();
  ASSERT_EQ (group_->rowCount (), 3);
  EXPECT_EQ (get_plugin_id_at_index (*group_, 0), ref0.id ());
  EXPECT_EQ (get_plugin_id_at_index (*group_, 1), stay.id ());
  EXPECT_EQ (get_plugin_id_at_index (*group_, 2), ref2.id ());
}

TEST_F (RemovePluginsCommandTest, RemoveAllPlugins)
{
  auto ref0 = create_and_append_plugin (*group_);
  auto ref1 = create_and_append_plugin (*group_);

  RemovePluginsCommand cmd (
    {
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref0, .source_group = group_.get (), .source_atl = nullptr },
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref1, .source_group = group_.get (), .source_atl = nullptr }
  },
    connections_manager_, registry_);

  cmd.redo ();
  EXPECT_EQ (group_->rowCount (), 0);

  cmd.undo ();
  ASSERT_EQ (group_->rowCount (), 2);
  EXPECT_EQ (get_plugin_id_at_index (*group_, 0), ref0.id ());
  EXPECT_EQ (get_plugin_id_at_index (*group_, 1), ref1.id ());
}

TEST_F (RemovePluginsCommandTest, RemoveNonContiguousPlugins)
{
  auto ref0 = create_and_append_plugin (*group_);
  auto stay1 = create_and_append_plugin (*group_);
  auto ref2 = create_and_append_plugin (*group_);
  auto stay3 = create_and_append_plugin (*group_);

  RemovePluginsCommand cmd (
    {
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref0, .source_group = group_.get (), .source_atl = nullptr },
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref2, .source_group = group_.get (), .source_atl = nullptr }
  },
    connections_manager_, registry_);

  cmd.redo ();
  ASSERT_EQ (group_->rowCount (), 2);
  EXPECT_EQ (get_plugin_id_at_index (*group_, 0), stay1.id ());
  EXPECT_EQ (get_plugin_id_at_index (*group_, 1), stay3.id ());

  cmd.undo ();
  ASSERT_EQ (group_->rowCount (), 4);
  EXPECT_EQ (get_plugin_id_at_index (*group_, 0), ref0.id ());
  EXPECT_EQ (get_plugin_id_at_index (*group_, 1), stay1.id ());
  EXPECT_EQ (get_plugin_id_at_index (*group_, 2), ref2.id ());
  EXPECT_EQ (get_plugin_id_at_index (*group_, 3), stay3.id ());
}

// --- Undo/redo cycles ---

TEST_F (RemovePluginsCommandTest, UndoSingleRemove)
{
  auto ref0 = create_and_append_plugin (*group_);
  auto ref1 = create_and_append_plugin (*group_);

  RemovePluginsCommand cmd (
    {
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref0, .source_group = group_.get (), .source_atl = nullptr }
  },
    connections_manager_, registry_);

  cmd.redo ();
  ASSERT_EQ (group_->rowCount (), 1);
  EXPECT_EQ (get_plugin_id_at_index (*group_, 0), ref1.id ());

  cmd.undo ();
  ASSERT_EQ (group_->rowCount (), 2);
  EXPECT_EQ (get_plugin_id_at_index (*group_, 0), ref0.id ());
  EXPECT_EQ (get_plugin_id_at_index (*group_, 1), ref1.id ());
}

TEST_F (RemovePluginsCommandTest, MultipleUndoRedoCycles)
{
  auto ref0 = create_and_append_plugin (*group_);
  auto ref1 = create_and_append_plugin (*group_);

  RemovePluginsCommand cmd (
    {
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref0, .source_group = group_.get (), .source_atl = nullptr },
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref1, .source_group = group_.get (), .source_atl = nullptr }
  },
    connections_manager_, registry_);

  for (const auto _ : std::views::iota (0, 3))
    {
      cmd.redo ();
      EXPECT_EQ (group_->rowCount (), 0);

      cmd.undo ();
      ASSERT_EQ (group_->rowCount (), 2);
      EXPECT_EQ (get_plugin_id_at_index (*group_, 0), ref0.id ());
      EXPECT_EQ (get_plugin_id_at_index (*group_, 1), ref1.id ());
    }
}

TEST_F (RemovePluginsCommandTest, SeversAndRestoresSendDestinations)
{
  auto ref =
    utils::create_object<plugins::SidechainTestPlugin> (registry_, registry_);
  group_->append_plugin (ref);
  auto * plugin = ref.get ();
  auto * dest_port =
    plugin->get_all_input_ports ().front ().get_object_as<dsp::AudioPort> ();
  ASSERT_NE (dest_port, nullptr);

  auto send_ref = utils::create_object<structure::tracks::ChannelSend> (
    registry_, registry_, dsp::PortType::Audio, false);
  auto * send = send_ref.get ();
  send->set_destination_port (
    dsp::PortUuidReference{ dest_port->get_uuid (), registry_ });
  ASSERT_TRUE (send->has_destination ());

  RemovePluginsCommand cmd (
    {
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref, .source_group = group_.get (), .source_atl = nullptr }
  },
    connections_manager_, registry_);

  cmd.redo ();
  EXPECT_FALSE (send->has_destination ());

  cmd.undo ();
  EXPECT_TRUE (send->has_destination ());
}

// --- Command text ---

TEST_F (RemovePluginsCommandTest, CommandTextSinglePlugin)
{
  auto ref = create_and_append_plugin (*group_);

  RemovePluginsCommand cmd (
    {
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref, .source_group = group_.get (), .source_atl = nullptr }
  },
    connections_manager_, registry_);

  EXPECT_EQ (cmd.text (), QString ("Remove Plugin"));
}

TEST_F (RemovePluginsCommandTest, CommandTextMultiplePlugins)
{
  auto ref0 = create_and_append_plugin (*group_);
  auto ref1 = create_and_append_plugin (*group_);

  RemovePluginsCommand cmd (
    {
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref0, .source_group = group_.get (), .source_atl = nullptr },
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref1, .source_group = group_.get (), .source_atl = nullptr }
  },
    connections_manager_, registry_);

  EXPECT_EQ (cmd.text (), QString ("Remove 2 Plugin(s)"));
}

// --- Null automation tracklist ---

TEST_F (RemovePluginsCommandTest, NullAutomationTracklist)
{
  auto ref0 = create_and_append_plugin (*group_);
  auto ref1 = create_and_append_plugin (*group_);

  RemovePluginsCommand cmd (
    {
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref0, .source_group = group_.get (), .source_atl = nullptr },
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref1, .source_group = group_.get (), .source_atl = nullptr }
  },
    connections_manager_, registry_);

  cmd.redo ();
  EXPECT_EQ (group_->rowCount (), 0);

  cmd.undo ();
  ASSERT_EQ (group_->rowCount (), 2);
  EXPECT_EQ (get_plugin_id_at_index (*group_, 0), ref0.id ());
  EXPECT_EQ (get_plugin_id_at_index (*group_, 1), ref1.id ());
}

// --- Automation track handling ---

TEST_F (RemovePluginsCommandTest, RemovePluginWithAutomationTrack)
{
  auto   ref = create_and_append_plugin (*group_);
  auto * plugin = ref.get ();

  auto param_ref = utils::create_object<dsp::ProcessorParameter> (
    registry_, registry_, dsp::ProcessorParameter::UniqueId (u8"test_param"),
    dsp::ParameterRange (dsp::ParameterRange::Type::Linear, 0.0f, 1.0f, 0.f, 0.f),
    u8"Test Param");
  plugin->add_parameter (param_ref);

  auto at = utils::create_object<structure::tracks::AutomationTrack> (
    registry_, tempo_map_wrapper_, registry_, param_ref);
  atl_->add_automation_track (at);
  ASSERT_EQ (atl_->rowCount (), 1);

  RemovePluginsCommand cmd (
    {
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref,
                                             .source_group = group_.get (),
                                             .source_atl = atl_.get () }
  },
    connections_manager_, registry_);

  cmd.redo ();
  EXPECT_EQ (group_->rowCount (), 0);
  EXPECT_EQ (atl_->rowCount (), 0);

  cmd.undo ();
  ASSERT_EQ (group_->rowCount (), 1);
  EXPECT_EQ (get_plugin_id_at_index (*group_, 0), ref.id ());
  EXPECT_EQ (atl_->rowCount (), 1);
  EXPECT_EQ (
    atl_->automation_track_at (0)->parameter (),
    param_ref.get_object_as<dsp::ProcessorParameter> ());
}

TEST_F (RemovePluginsCommandTest, RemovePluginWithMultipleAutomationTracks)
{
  auto   ref = create_and_append_plugin (*group_);
  auto * plugin = ref.get ();

  auto param0 = utils::create_object<dsp::ProcessorParameter> (
    registry_, registry_, dsp::ProcessorParameter::UniqueId (u8"param_0"),
    dsp::ParameterRange (dsp::ParameterRange::Type::Linear, 0.0f, 1.0f, 0.f, 0.f),
    u8"Param 0");
  auto param1 = utils::create_object<dsp::ProcessorParameter> (
    registry_, registry_, dsp::ProcessorParameter::UniqueId (u8"param_1"),
    dsp::ParameterRange (dsp::ParameterRange::Type::Linear, 0.0f, 1.0f, 0.f, 0.f),
    u8"Param 1");
  plugin->add_parameter (param0);
  plugin->add_parameter (param1);

  atl_->add_automation_track (
    utils::create_object<structure::tracks::AutomationTrack> (
      registry_, tempo_map_wrapper_, registry_, param0));
  atl_->add_automation_track (
    utils::create_object<structure::tracks::AutomationTrack> (
      registry_, tempo_map_wrapper_, registry_, param1));
  ASSERT_EQ (atl_->rowCount (), 2);

  RemovePluginsCommand cmd (
    {
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref,
                                             .source_group = group_.get (),
                                             .source_atl = atl_.get () }
  },
    connections_manager_, registry_);

  cmd.redo ();
  EXPECT_EQ (group_->rowCount (), 0);
  EXPECT_EQ (atl_->rowCount (), 0);

  cmd.undo ();
  ASSERT_EQ (group_->rowCount (), 1);
  EXPECT_EQ (atl_->rowCount (), 2);
}

TEST_F (
  RemovePluginsCommandTest,
  RemovePluginWithAutomationMultipleUndoRedoCycles)
{
  auto   ref = create_and_append_plugin (*group_);
  auto * plugin = ref.get ();

  auto param0 = utils::create_object<dsp::ProcessorParameter> (
    registry_, registry_, dsp::ProcessorParameter::UniqueId (u8"param_0"),
    dsp::ParameterRange (dsp::ParameterRange::Type::Linear, 0.0f, 1.0f, 0.f, 0.f),
    u8"Param 0");
  auto param1 = utils::create_object<dsp::ProcessorParameter> (
    registry_, registry_, dsp::ProcessorParameter::UniqueId (u8"param_1"),
    dsp::ParameterRange (dsp::ParameterRange::Type::Linear, 0.0f, 1.0f, 0.f, 0.f),
    u8"Param 1");
  plugin->add_parameter (param0);
  plugin->add_parameter (param1);

  atl_->add_automation_track (
    utils::create_object<structure::tracks::AutomationTrack> (
      registry_, tempo_map_wrapper_, registry_, param0));
  atl_->add_automation_track (
    utils::create_object<structure::tracks::AutomationTrack> (
      registry_, tempo_map_wrapper_, registry_, param1));
  ASSERT_EQ (atl_->rowCount (), 2);

  RemovePluginsCommand cmd (
    {
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref,
                                             .source_group = group_.get (),
                                             .source_atl = atl_.get () }
  },
    connections_manager_, registry_);

  for (const auto _ : std::views::iota (0, 3))
    {
      cmd.redo ();
      EXPECT_EQ (group_->rowCount (), 0);
      EXPECT_EQ (atl_->rowCount (), 0);

      cmd.undo ();
      ASSERT_EQ (group_->rowCount (), 1);
      EXPECT_EQ (get_plugin_id_at_index (*group_, 0), ref.id ());
      ASSERT_EQ (atl_->rowCount (), 2);
      EXPECT_EQ (
        atl_->automation_track_at (0)->parameter (),
        param0.get_object_as<dsp::ProcessorParameter> ());
      EXPECT_EQ (
        atl_->automation_track_at (1)->parameter (),
        param1.get_object_as<dsp::ProcessorParameter> ());
    }
}

TEST_F (RemovePluginsCommandTest, RedoClosesPluginWindow)
{
  auto   ref = create_and_append_plugin (*group_);
  auto * plugin = ref.get ();
  plugin->setUiVisible (true);
  ASSERT_TRUE (plugin->uiVisible ());

  RemovePluginsCommand cmd (
    {
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref, .source_group = group_.get (), .source_atl = nullptr }
  },
    connections_manager_, registry_);

  cmd.redo ();
  EXPECT_FALSE (plugin->uiVisible ());
}

TEST_F (RemovePluginsCommandTest, RedoAfterReopenClosesPluginWindow)
{
  auto   ref = create_and_append_plugin (*group_);
  auto * plugin = ref.get ();

  RemovePluginsCommand cmd (
    {
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref, .source_group = group_.get (), .source_atl = nullptr }
  },
    connections_manager_, registry_);

  cmd.redo ();
  EXPECT_FALSE (plugin->uiVisible ());

  cmd.undo ();
  EXPECT_FALSE (plugin->uiVisible ());

  plugin->setUiVisible (true);
  ASSERT_TRUE (plugin->uiVisible ());

  cmd.redo ();
  EXPECT_FALSE (plugin->uiVisible ());
}

TEST_F (RemovePluginsCommandTest, RedoSkipsAlreadyClosedWindows)
{
  auto   ref = create_and_append_plugin (*group_);
  auto * plugin = ref.get ();
  ASSERT_FALSE (plugin->uiVisible ());

  RemovePluginsCommand cmd (
    {
      RemovePluginsCommand::PluginRemoveInfo{
                                             .plugin_ref = ref, .source_group = group_.get (), .source_atl = nullptr }
  },
    connections_manager_, registry_);

  cmd.redo ();
  EXPECT_FALSE (plugin->uiVisible ());
  EXPECT_EQ (group_->rowCount (), 0);
}

} // namespace zrythm::commands
