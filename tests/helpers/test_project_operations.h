// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <memory>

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

#include <QUuid>

#include "operations/builtin_operations.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/operation_registry.h"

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

  operations::OperationRegistry registry_;
  /** The registry of the application state of the test; it stays empty. */
  utils::ObjectRegistry                             app_registry_;
  std::unique_ptr<utils::CompositeObjectRegistry>   composite_registry_;
  std::unique_ptr<operations::OperationEnvironment> environment_;
  std::unique_ptr<operations::OperationDispatcher>  dispatcher_;
};

} // namespace zrythm::test_helpers
