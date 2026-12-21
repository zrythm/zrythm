// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <functional>
#include <memory>
#include <optional>

#include "plugins/plugin_catalog.h"
#include "plugins/plugin_factory.h"
#include "services/clipboard.h"
#include "structure/project/chord_pad_bank.h"
#include "structure/project/project.h"
#include "structure/tracks/channel_send_routing.h"
#include "structure/tracks/tracklist.h"
#include "undo/undo_stack.h"
#include "utils/composite_object_registry.h"
#include "utils/object_registry.h"
#include "utils/utf8_string.h"

#include <QObject>
#include <QUuid>

#include "operations/builtin_operations.h"
#include "operations/job.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/operation_registry.h"
#include "operations/plugin_operations.h"

namespace zrythm::test_helpers
{

/**
 * @brief The operations of a project in a test: the builtin operations
 * over @p project and @p undo_stack, with empty session hooks.
 *
 * A constructor without @p clipboard gives the operations no clipboard,
 * so the clipboard operations refuse with Unavailable. A constructor
 * with @p clipboard reaches it from the operations and gives them the
 * project registry of @p project for imports.
 * A constructor with a chord pad bank gives the operations that bank;
 * otherwise the chordpad operations refuse with Unavailable.
 *
 * It must outlive every job the operations start.
 */
class TestProjectOperations
{
public:
  /**
   * @brief The operations of @p project with the plugins of @p catalog
   * instantiated through the plugin factory of @p project.
   */
  TestProjectOperations (
    structure::project::Project       &project,
    undo::UndoStack                   &undo_stack,
    plugins::discovery::PluginCatalog &catalog)
      : TestProjectOperations (project, undo_stack, catalog, project.pluginFactory ())
  {
  }

  /**
   * @brief The operations of @p project with the plugins of @p catalog
   * instantiated through @p plugin_factory.
   */
  TestProjectOperations (
    structure::project::Project       &project,
    undo::UndoStack                   &undo_stack,
    plugins::discovery::PluginCatalog &catalog,
    plugins::PluginFactory            &plugin_factory)
      : TestProjectOperations (project, undo_stack, catalog, plugin_factory, nullptr)
  {
  }

  /**
   * @brief The operations of @p project with the plugins of @p catalog
   * instantiated through @p plugin_factory, and with @p clipboard as
   * the session clipboard.
   */
  TestProjectOperations (
    structure::project::Project       &project,
    undo::UndoStack                   &undo_stack,
    plugins::discovery::PluginCatalog &catalog,
    plugins::PluginFactory            &plugin_factory,
    services::Clipboard               &clipboard)
      : TestProjectOperations (project, undo_stack, catalog, plugin_factory, &clipboard)
  {
  }

  /**
   * @brief The operations of @p project with the plugins of @p catalog
   * instantiated through @p plugin_factory, and with @p chord_pad_bank as
   * the project's chord pad bank.
   */
  TestProjectOperations (
    structure::project::Project       &project,
    undo::UndoStack                   &undo_stack,
    plugins::discovery::PluginCatalog &catalog,
    plugins::PluginFactory            &plugin_factory,
    structure::project::ChordPadBank  &chord_pad_bank)
      : TestProjectOperations (
          project,
          undo_stack,
          catalog,
          plugin_factory,
          nullptr,
          &chord_pad_bank)
  {
  }

  /** The dispatcher the operations of the project are invoked through. */
  [[nodiscard]] operations::OperationDispatcher &dispatcher ()
  {
    return *dispatcher_;
  }

  /** The environment the operations act on. */
  [[nodiscard]] operations::OperationEnvironment &environment ()
  {
    return *environment_;
  }

  /**
   * @brief Adds @p descriptor through plugin.add, to @p track and @p
   * index when they are given, and calls @p on_added with the plugin
   * once it joined its group. The handler also runs in the call when
   * the plugin instantiated before plugin.add returned.
   *
   * An add that did not apply calls no handler.
   */
  void add_plugin (
    const plugins::PluginDescriptor                   &descriptor,
    std::function<void (plugins::PluginUuidReference)> on_added,
    std::optional<structure::tracks::Track *>          track = std::nullopt,
    std::optional<int>                                 index = std::nullopt)
  {
    const auto report = dispatcher_->invoke (
      operations::plugin_add_operation (),
      operations::PluginDescriptorRef{
        .identity = descriptor.identity (),
        .path_or_id = descriptor.source_identifier () },
      track, index);
    if (!report.job.has_value ())
      {
        report_added (report, on_added);
        return;
      }
    operations::call_when_job_ends (
      environment_->jobs (), report.job->id, job_context_,
      [this, added_handler = std::move (on_added)] (
        const operations::OperationReport &ended) {
        report_added (ended, added_handler);
      });
  }

private:
  TestProjectOperations (
    structure::project::Project       &project,
    undo::UndoStack                   &undo_stack,
    plugins::discovery::PluginCatalog &catalog,
    plugins::PluginFactory            &plugin_factory,
    services::Clipboard *              clipboard,
    structure::project::ChordPadBank * chord_pad_bank = nullptr)
      : composite_registry_ (
          std::make_unique<utils::CompositeObjectRegistry> (
            project.get_registry (),
            app_registry_)),
        environment_ (
          std::make_unique<operations::OperationEnvironment> (
            *composite_registry_,
            project.get_registry (),
            undo_stack,
            *project.tracklist ()->collection (),
            *project.track_factory_,
            *project.tracklist ()->trackRouting (),
            *project.tracklist ()->channelSendRouting (),
            *project.tracklist ()->singletonTracks (),
            *project.port_connections_manager_,
            *project.arrangerObjectFactory (),
            *project.tempoObjectManager (),
            *project.getTempoMap (),
            *project.clipLauncher ()->scenes (),
            project.transport_.get (),
            operations::SessionHooks{},
            clipboard != nullptr
              ? operations::ClipboardSupport (
                  *clipboard,
                  project.projectRegistry (),
                  [&project] () {
                    return project.project_id ().toString (QUuid::WithoutBraces);
                  })
              : operations::ClipboardSupport{},
            operations::PluginSupport{
              catalog, plugin_factory, *project.modulators () },
            chord_pad_bank))
  {
    operations::register_builtin_operations (registry_);
    dispatcher_ = std::make_unique<operations::OperationDispatcher> (
      registry_, *environment_);
  }

  /**
   * @brief Calls @p on_added with the plugin that @p report names.
   *
   * @p report is the final report of a plugin.add. A report that did
   * not apply, or that names no registered plugin, calls no handler.
   */
  void report_added (
    const operations::OperationReport                        &report,
    const std::function<void (plugins::PluginUuidReference)> &on_added)
  {
    if (
      !report.applied () || !report.result.is_object ()
      || !report.result.contains ("plugin"))
      {
        return;
      }
    auto  &registry = environment_->object_registry ();
    auto * plugin = qobject_cast<
      plugins::Plugin *> (registry.find_by_raw_uuid (QUuid (
      utils::Utf8String::from_utf8_encoded_string (
        report.result.at ("plugin").get<std::string> ())
        .to_qstring ())));
    if (plugin != nullptr)
      {
        on_added (plugins::PluginUuidReference{ plugin->get_uuid (), registry });
      }
  }

  /** Receives the ends of the jobs that add_plugin() starts. */
  QObject                       job_context_;
  operations::OperationRegistry registry_;
  /** The registry of the application state of the test; it stays empty. */
  utils::ObjectRegistry                             app_registry_;
  std::unique_ptr<utils::CompositeObjectRegistry>   composite_registry_;
  std::unique_ptr<operations::OperationEnvironment> environment_;
  std::unique_ptr<operations::OperationDispatcher>  dispatcher_;
};

} // namespace zrythm::test_helpers
