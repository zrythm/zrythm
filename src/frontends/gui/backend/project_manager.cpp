// SPDX-FileCopyrightText: © 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <filesystem>
#include <functional>
#include <tuple>
#include <vector>

#include "utils/format_qt.h"
#include <fmt/std.h>

#include "bootstrap/app_scope.h"
#include "bootstrap/session.h"
#include "frontends/gui/backend/os_clipboard.h"
#include "frontends/gui/backend/project_manager.h"
#include "frontends/gui/backend/project_session.h"
#include "frontends/gui/backend/qt_plugin_host_window.h"
#include "frontends/gui/backend/x11_plugin_host_window.h"
#include "frontends/gui/backend/zrythm_application.h"
#include "frontends/scripting/script_service.h"
#include "plugins/plugin.h"
#include "plugins/plugin_protocol.h"
#include "structure/project/project_directory.h"
#include "structure/tracks/track.h"
#include "structure/tracks/tracklist.h"
#include "utils/directory_manager.h"
#include "utils/exceptions.h"
#include "utils/io_utils.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QQmlEngine>
#include <QUrl>

#include <fmt/format.h>

using namespace std::chrono_literals;
using zrythm::utils::ZrythmException;
namespace zrythm::frontends::gui
{

namespace
{

/**
 * @brief Throws a ZrythmException if no audio device is available.
 *
 * Opening a project requires audio hardware (the project's tempo map
 * and processing graph are built from the device's sample rate and
 * buffer size). The dummy engine counts as available hardware.
 */
void
throw_if_no_audio_device ()
{
  auto * zapp = dynamic_cast<ZrythmApplication *> (qApp);
  if (zapp != nullptr)
    {
      try
        {
          // Throws when no device is open
          std::ignore = zapp->hw_audio_interface ().get_device_info ();
          return;
        }
      catch (const ZrythmException &)
        {
          // Reported below with a message for the user
        }
    }
  throw ZrythmException (
    QObject::tr (
      "No audio device is open. Select an audio device in the device "
      "settings and try again."));
}

/**
 * @brief Attaches the generic UI tracking to the plugins in the tracks
 * and the modulators of @p session.
 *
 * Restores generic windows for plugins saved with a visible UI.
 *
 * Main thread only.
 */
void
register_plugin_uis (ProjectSession &session)
{
  for (
    const auto &tr_ref :
    session.project ()->tracklist ()->collection ()->tracks ())
    {
      std::vector<plugins::PluginUuidReference> plugins;
      tr_ref.get ()->collect_plugins (plugins);
      for (const auto &pl_ref : plugins)
        {
          session.genericPluginUiController ()->trackPluginUiVisibility (
            pl_ref.get ());
        }
    }
  for (const auto &pl_ref : session.project ()->modulators ()->get_plugins ())
    {
      session.genericPluginUiController ()->trackPluginUiVisibility (
        pl_ref.get ());
    }
}

} // namespace

ProjectManager::ProjectManager (
  utils::AppSettings &app_settings,
  QObject *           parent)
    : QObject (parent), app_settings_ (app_settings),
      recent_projects_model_ (new RecentProjectsModel (app_settings, this)),
      clipboard_ (make_clipboard_bridged_to_os (this)),
      active_session_manager_ (
        utils::make_qobject_unique<bootstrap::ActiveSessionManager> (
          bootstrap::ActiveSessionManager::HostHooks{
            .session_factory =
              [this] (const std::filesystem::path &project_dir) {
                return make_session (project_dir);
              },
            .session_preparer =
              [] (bootstrap::Session &session) {
                register_plugin_uis (dynamic_cast<ProjectSession &> (session));
              } },
          this))
{
  z_debug ("Initializing project manager...");
  init_templates ();
  auto * manager = active_session_manager_.get ();
  QObject::connect (
    manager, &bootstrap::ActiveSessionManager::projectLoadingFailed, this,
    &ProjectManager::projectLoadingFailed);
  QObject::connect (
    manager, &bootstrap::ActiveSessionManager::pluginsFailedToLoad, this,
    &ProjectManager::pluginsFailedToLoad);
  QObject::connect (
    manager, &bootstrap::ActiveSessionManager::projectWorkEnded, this,
    &ProjectManager::projectWorkEnded);
  QObject::connect (
    manager, &bootstrap::ActiveSessionManager::activeSessionChanged, this,
    [this] (bootstrap::Session * session) {
      Q_EMIT activeSessionChanged (dynamic_cast<ProjectSession *> (session));
    });
  QObject::connect (
    manager, &bootstrap::ActiveSessionManager::projectLoaded, this,
    [this] (bootstrap::Session * session) {
      recent_projects_model_->addRecentProject (session->project_directory ());
      Q_EMIT projectLoaded (dynamic_cast<ProjectSession *> (session));
    });
}

namespace
{

/**
 * @brief Returns the directories directly inside @p dir that hold a
 * project file, in path order.
 *
 * A read error reports a warning; the entries found before it are
 * returned.
 */
std::vector<std::filesystem::path>
project_directories_in (const std::filesystem::path &dir)
{
  std::vector<std::filesystem::path> ret;
  try
    {
      for (const auto &entry : std::filesystem::directory_iterator{ dir })
        {
          if (
            structure::project::classify_directory (entry.path ())
            == structure::project::DirectoryContent::ContainsProjectFile)
            {
              z_info ("Template found: {}", entry.path ());
              ret.push_back (entry.path ());
            }
        }
    }
  catch (const std::filesystem::filesystem_error &e)
    {
      z_warning ("Failed to read the directory {}: {}", dir, e.what ());
    }
  std::ranges::sort (ret);
  return ret;
}

} // namespace

void
ProjectManager::init_templates ()
{
  z_info ("Initializing templates...");

  auto &dir_mgr =
    dynamic_cast<ZrythmApplication *> (qApp)->get_directory_manager ();
  for (
    const auto dir_type :
    { IDirectoryManager::DirectoryType::USER_TEMPLATES,
      IDirectoryManager::DirectoryType::SYSTEM_TEMPLATES })
    {
      const auto templates_dir = dir_mgr.get_dir (dir_type);
      if (!std::filesystem::is_directory (templates_dir))
        {
          continue;
        }
      const auto project_dirs = project_directories_in (templates_dir);
      templates_.insert (
        templates_.end (), project_dirs.begin (), project_dirs.end ());
    }

  z_debug ("done");
}

ProjectManager *
ProjectManager::get_instance ()
{
  if (dynamic_cast<ZrythmApplication *> (qApp) == nullptr)
    return nullptr;

  return dynamic_cast<ZrythmApplication *> (qApp)->projectManager ();
}

ProjectManager::TemplateList
ProjectManager::get_templates () const
{
  z_trace ("Returning {} templates", templates_.size ());
  return templates_;
}

QString
ProjectManager::getNextAvailableProjectName (
  const QUrl    &directory,
  const QString &name)
{
  /* get next available "Untitled Project" */
  if (!directory.isLocalFile ())
    {
      return name;
    }
  z_debug (
    "original dir: tostring {}, tolocalfile {}, todisplaystring {}",
    directory.toString (), directory.toLocalFile (),
    directory.toDisplayString ());
  auto tmp =
    utils::Utf8String::from_qstring (directory.toLocalFile ()).to_path ()
    / utils::Utf8String::from_qstring (name).to_path ();
  auto dir = utils::io::get_next_available_filepath (tmp);
  auto ret = utils::Utf8String::from_path (dir.filename ()).to_qstring ();
  z_debug ("Next available untitled project name for '{}': {}", tmp, ret);
  return ret;
}

bool
ProjectManager::isValidProjectName (const QString &name)
{
  return utils::io::is_valid_file_name (
    utils::Utf8String::from_qstring (name).view ());
}

ProjectManager::SaveTargetState
ProjectManager::classifySaveTarget (
  const QUrl    &parent_directory,
  const QString &name)
{
  if (!isValidProjectName (name))
    return InvalidName;

  const auto parent_path =
    utils::Utf8String::from_qurl (parent_directory).to_path ();
  if (parent_path.empty () || parent_path.is_relative ())
    return Unknown;

  using structure::project::DirectoryContent;
  switch (structure::project::classify_save_target (
    parent_path, utils::Utf8String::from_qstring (name)))
    {
    case DirectoryContent::NonExistent:
      return NonExistent;
    case DirectoryContent::Empty:
      return Empty;
    case DirectoryContent::ContainsProjectFile:
      return ContainsProjectFile;
    case DirectoryContent::OtherContent:
      return OtherContent;
    case DirectoryContent::Unknown:
      break;
    }
  return Unknown;
}

RecentProjectsModel *
ProjectManager::getRecentProjects () const
{
  z_trace ("Getting recent projects...");
  return recent_projects_model_;
}

std::unique_ptr<plugins::PluginHostWindow>
ProjectManager::create_window_for_plugin (plugins::Plugin &plugin) const
{
  // While a project is being loaded, no session is active, but a plugin
  // editor restore queued during deserialization can already arrive here;
  // the track lookup then misses and the window title falls back to
  // "<no track>"
  const auto * active_session = active_session_manager_->active_session ();
  const auto   track_ref =
    active_session != nullptr
      ? active_session->project ()->tracklist ()->get_track_for_plugin (
          plugin.get_uuid ())
      : std::optional<structure::tracks::TrackUuidReference>{};
  const auto * configuration = plugin.configuration ();
  const auto   format =
    configuration->descriptor () != nullptr
      ? configuration->descriptor ()->format ()
      : utils::Utf8String::from_utf8_encoded_string (
          plugins::Protocol::to_string (configuration->identity ().protocol_))
          .to_qstring ();
  const auto title = utils::Utf8String::from_utf8_encoded_string (
    fmt::format (
      "{} - {} [{}]",
      track_ref.has_value ()
        ? track_ref->get ()->name ()
        : QObject::tr ("<no track>"),
      plugin.get_node_name (), format));
  // Plugin editors need X11 windows. Under Wayland sessions Qt would create
  // Wayland surfaces, so use a raw X11 window (via XWayland); everywhere else
  // Qt's platform matches the plugin windowing system (xcb, Win32, Cocoa)
  std::unique_ptr<plugins::PluginHostWindow> ret;
  if (QGuiApplication::platformName ().startsWith (u"wayland"))
    {
      auto x11_window = std::make_unique<X11PluginHostWindow> (plugin);
      if (!x11_window->is_valid ())
        {
          // No usable X connection - the plugin falls back to the generic UI
          z_warning ("X11 host window unavailable (no X server?)");
          return nullptr;
        }
      ret = std::move (x11_window);
    }
  else
    {
      ret = std::make_unique<QtPluginHostWindow> (plugin);
    }
  ret->setTitle (title.to_qstring ());
  return ret;
}

utils::QObjectUniquePtr<ProjectSession>
ProjectManager::make_session (const std::filesystem::path &project_dir)
{
  throw_if_no_audio_device ();
  auto * zapp = dynamic_cast<ZrythmApplication *> (qApp);
  auto   prj = utils::make_qobject_unique<structure::project::Project> (
    app_settings_, [project_dir] () { return project_dir; },
    zapp->hw_audio_interface (), *zapp->deviceManager (),
    zapp->pluginManager ()->get_format_manager (),
    [this] (plugins::Plugin &plugin) {
      return create_window_for_plugin (plugin);
    },
    *zapp->controlRoom ()->metronome (), *zapp->controlRoom ()->monitorFader (),
    *zapp->pluginManager ()->getPluginDescriptors (),
    zapp->pluginManager ()->get_lv2_world ());
  return utils::make_qobject_unique<ProjectSession> (
    app_settings_, *clipboard_, zapp->appScope ().registry (), std::move (prj),
    *zapp->notificationCenter (),
    bootstrap::Session::HostHooks{
      // ProjectSession fills these two itself
      .selection_provider = {},
      .status_message_sink = {},
      .quit_request = zapp->quit_request (),
      .load_request = zapp->load_request (),
      .script_run_starter = zapp->script_run_starter (),
      .script_check_request = frontends::scripting::make_script_check_request () },
    *zapp->pluginManager ()->getPluginDescriptors ());
}

bool
ProjectManager::createNewProject (
  const QUrl    &directory,
  const QString &name,
  const QString &templateDirectory)
{
  auto result = active_session_manager_->create_project (
    utils::Utf8String::from_qurl (directory).to_path (),
    utils::Utf8String::from_qstring (name),
    utils::Utf8String::from_qstring (templateDirectory).to_path ());
  if (!result)
    {
      Q_EMIT projectLoadingFailed (result.error ());
      return false;
    }
  return true;
}

frontends::gui::qquick::QFutureQmlWrapper *
ProjectManager::loadProject (const QString &filepath)
{
  auto result = active_session_manager_->load_project (
    utils::Utf8String::from_qstring (filepath).to_path ());
  if (!result)
    {
      z_warning ("Project load refused: {}", result.error ());
      return nullptr;
    }

  auto * wrapper =
    new frontends::gui::qquick::QFutureQmlWrapperT<QString> (*result);
  QQmlEngine::setObjectOwnership (wrapper, QQmlEngine::JavaScriptOwnership);

  return wrapper;
}

ProjectSession *
ProjectManager::activeSession () const
{
  return dynamic_cast<ProjectSession *> (
    active_session_manager_->active_session ());
}

void
ProjectManager::setActiveSession (ProjectSession * project)
{
  active_session_manager_->set_active_session (project);
}

bool
ProjectManager::is_project_work_in_progress () const
{
  return active_session_manager_->is_project_work_in_progress ();
}

void
ProjectManager::call_when_project_work_ends (
  QObject *              context,
  std::function<void ()> callback)
{
  active_session_manager_->call_when_project_work_ends (
    context, std::move (callback));
}
}
