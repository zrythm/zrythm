// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cassert>
#include <exception>
#include <functional>
#include <utility>

#include "utils/format_qt.h"
#include <fmt/std.h>

#include "bootstrap/active_session_manager.h"
#include "bootstrap/session.h"
#include "dsp/chord_descriptor.h"
#include "dsp/musical_scale.h"
#include "plugins/plugin.h"
#include "services/project_file.h"
#include "structure/project/project.h"
#include "structure/project/project_directory.h"
#include "structure/project/project_ui_state.h"
#include "utils/exceptions.h"
#include "utils/io_utils.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"
#include "utils/version.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QMetaObject>
#include <QPromise>
#include <QStringList>
#include <QThread>
#include <QtConcurrentRun>

#include "operations/job.h"
#include "operations/operation_dispatcher.h"
#include <fmt/format.h>
#include <nlohmann/json.hpp>

using zrythm::utils::ZrythmException;

namespace zrythm::bootstrap
{

ActiveSessionManager::ActiveSessionManager (HostHooks hooks, QObject * parent)
    : QObject (parent), hooks_ (std::move (hooks))
{
  assert (hooks_.session_factory);
  QObject::connect (
    &creation_watcher_, &QFutureWatcherBase::finished, this,
    &ActiveSessionManager::reportProjectWorkMayHaveEnded);
  QObject::connect (
    &load_watcher_, &QFutureWatcherBase::finished, this,
    &ActiveSessionManager::reportProjectWorkMayHaveEnded);
}

ActiveSessionManager::~ActiveSessionManager () = default;

namespace
{

// Progress values (0-100) and the step each one is shown during:
// 5-40: Verifying the directory, reading and parsing the project file
// 40-50: Creating the project object
// 50-70: Deserializing data
// 70-85: Setting up the project
// 85-100: Rebuilding the graph and starting the engine
constexpr int kStageVerifyDir = 5;
constexpr int kStageReadFile = 15;
constexpr int kStageParseJson = 25;
constexpr int kStageCreateProject = 40;
constexpr int kStageDeserialize = 50;
constexpr int kStageSetup = 70;
constexpr int kStageRebuildGraph = 85;
constexpr int kStageStartEngine = 95;
constexpr int kStageDone = 100;

/**
 * @brief Runs @p func on the main thread and waits for it to finish.
 *
 * Must be called from another thread than the main thread.
 *
 * @throw ZrythmException when @p func could not be run on the main
 * thread.
 * @throw Any exception thrown by @p func, rethrown on the calling
 * thread.
 */
void
run_on_main_thread_blocking (const std::function<void ()> &func)
{
  assert (QThread::currentThread () != qApp->thread ());
  std::exception_ptr main_thread_error;
  const auto         invoked = QMetaObject::invokeMethod (
    qApp,
    [&func, &main_thread_error] {
      // Exceptions cannot propagate through a queued invocation: capture
      // them here and rethrow on the calling thread below
      try
        {
          func ();
        }
      catch (...)
        {
          main_thread_error = std::current_exception ();
        }
    },
    Qt::BlockingQueuedConnection);
  if (!invoked)
    {
      throw ZrythmException (
        "A step of the project creation could not be run on the main "
        "thread");
    }
  if (main_thread_error)
    {
      std::rethrow_exception (main_thread_error);
    }
}

/**
 * @brief Deserializes @p json into @p session and gives it the title
 * @p title.
 *
 * @param source_project_dir Directory the JSON was read from, when it
 * is not the directory @p session lives in (see
 * ProjectLoader::deserialize()).
 *
 * Main thread only.
 */
void
deserialize_session (
  Session                     &session,
  const nlohmann::json        &json,
  const utils::Utf8String     &title,
  const std::filesystem::path &source_project_dir = {})
{
  services::ProjectLoader::deserialize (
    json, *session.project (), *session.ui_state (), *session.undo_stack (),
    source_project_dir);
  session.set_title (title.to_qstring ());
  session.ui_state ()->clipEditor ()->init ();
}

} // namespace

bool
ActiveSessionManager::adopt_session (
  utils::QObjectUniquePtr<Session> session,
  const std::filesystem::path     &project_dir,
  const StageReporter             &report_stage)
{
  const auto report = [&report_stage] (int value, const QString &text) {
    if (report_stage)
      {
        report_stage (value, text);
      }
  };

  if (active_session_ != nullptr)
    {
      z_warning (
        "A project became active while another one was being prepared; "
        "discarding the prepared project");
      Q_EMIT projectLoadingFailed (tr (
        "A project is already open. Close it before opening or creating "
        "another one."));
      return false;
    }

  auto * session_ptr = session.get ();
  session_ptr->set_project_directory (
    utils::Utf8String::from_path (project_dir).to_qstring ());

  if (hooks_.session_preparer)
    {
      hooks_.session_preparer (*session_ptr);
    }

  report (kStageRebuildGraph, tr ("Rebuilding audio graph..."));
  session_ptr->project ()->engine ()->graph_dispatcher ().recalc_graph (false);

  report (kStageStartEngine, tr ("Starting engine..."));
  session_ptr->project ()->engine ()->set_running (true);

  // Expose the session as active only once it is fully set up,
  // so no event delivery can observe a half-initialized session. The
  // session stays owned by this function until then and is destroyed
  // when a step throws.
  set_active_session (session.release ());

  Q_EMIT projectLoaded (session_ptr);

  report_plugins_failed_to_load (*session_ptr->project ());

  return true;
}

utils::QObjectUniquePtr<Session>
ActiveSessionManager::create_default (
  const std::filesystem::path &project_dir,
  const utils::Utf8String     &name)
{
  z_info ("Creating default project '{}' in {}", name, project_dir);

  utils::QObjectUniquePtr<Session> project_session;
  run_on_main_thread_blocking ([&] {
    // registries and registry objects must be created on the main
    // thread
    auto session = hooks_.session_factory (project_dir);
    session->set_title (name.to_qstring ());
    session->project ()->add_default_tracks ();
    session->ui_state ()->clipEditor ()->init ();
    session->ui_state ()->chordPadBank ()->applyPresetFromScale (
      dsp::MusicalScale::ScaleType::Aeolian, dsp::MusicalNote::A);
    project_session = std::move (session);
  });

  z_debug ("done creating default project");

  return project_session;
}

std::expected<QFuture<QString>, QString>
ActiveSessionManager::create_project (
  const std::filesystem::path &parent_directory,
  const utils::Utf8String     &name,
  const std::filesystem::path &template_dir)
{
  if (active_session_ != nullptr)
    {
      z_warning ("A project is open; refusing to create a new project");
      return std::unexpected (
        tr ("A project is already open. Close it before creating a new one."));
    }
  if (is_project_operation_in_progress ())
    {
      z_warning (
        "A project load or creation is in progress; refusing to create a "
        "new project");
      return std::unexpected (tr (
        "Another project is already being opened or created. Wait for it "
        "to finish."));
    }

  if (!utils::io::is_valid_file_name (name.view ()))
    {
      z_warning ("project name '{}' cannot be used as a folder name", name);
      return std::unexpected (
        tr (
          "'%1' cannot be used as a project name. Use a name that works as "
          "a folder name on all systems.")
          .arg (name.to_qstring ()));
    }
  if (parent_directory.empty () || parent_directory.is_relative ())
    {
      z_warning (
        "could not check the target folder '{}/{}'", parent_directory, name);
      return std::unexpected (
        tr ("Zrythm could not check the folder for '%1'.")
          .arg (name.to_qstring ()));
    }
  using structure::project::DirectoryContent;
  switch (structure::project::classify_save_target (parent_directory, name))
    {
    case DirectoryContent::NonExistent:
    case DirectoryContent::Empty:
      break;
    case DirectoryContent::ContainsProjectFile:
      z_warning ("a project already exists at '{}/{}'", parent_directory, name);
      return std::unexpected (
        tr (
          "A project with the name '%1' already exists in this location. "
          "Choose another name or location.")
          .arg (name.to_qstring ()));
    case DirectoryContent::OtherContent:
      z_warning (
        "folder '{}/{}' already exists and holds other files", parent_directory,
        name);
      return std::unexpected (
        tr (
          "The folder for '%1' already exists and holds other files. "
          "Choose another name or location.")
          .arg (name.to_qstring ()));
    case DirectoryContent::Unknown:
      z_warning (
        "could not check the target folder '{}/{}'", parent_directory, name);
      return std::unexpected (
        tr ("Zrythm could not check the folder for '%1'.")
          .arg (name.to_qstring ()));
    }

  if (!template_dir.empty () && template_dir.is_relative ())
    {
      z_warning ("template directory '{}' is a relative path", template_dir);
      return std::unexpected (
        tr ("The template at '%1' cannot be used: give an absolute path.")
          .arg (utils::Utf8String::from_path (template_dir).to_qstring ()));
    }
  if (!template_dir.empty ())
    {
      const auto template_dir_text =
        utils::Utf8String::from_path (template_dir).to_qstring ();
      switch (structure::project::classify_directory (template_dir))
        {
        case DirectoryContent::ContainsProjectFile:
          break;
        case DirectoryContent::NonExistent:
          z_warning ("template directory '{}' does not exist", template_dir);
          return std::unexpected (
            tr (
              "The template at '%1' cannot be used: the directory does not "
              "exist.")
              .arg (template_dir_text));
        case DirectoryContent::Empty:
          z_warning ("template directory '{}' is empty", template_dir);
          return std::unexpected (
            tr ("The template at '%1' cannot be used: the directory is empty.")
              .arg (template_dir_text));
        case DirectoryContent::OtherContent:
          z_warning ("'{}' is not a project directory", template_dir);
          return std::unexpected (
            tr (
              "The template at '%1' cannot be used: the path is not a project "
              "directory.")
              .arg (template_dir_text));
        case DirectoryContent::Unknown:
          z_warning ("template directory '{}' cannot be read", template_dir);
          return std::unexpected (
            tr (
              "The template at '%1' cannot be used: the directory cannot be "
              "read.")
              .arg (template_dir_text));
        }
    }

  z_debug (
    "Creating new project in {} (template {})", parent_directory, template_dir);

  const auto project_dir_path = parent_directory / name.to_path ();

  creation_future_ =
    QtConcurrent::run (
      [name, template_dir, project_dir_path,
       this] () -> utils::QObjectUniquePtr<Session> {
        if (template_dir.empty ())
          {
            return create_default (project_dir_path, name);
          }

        // The new project is built from the template's project file
        const auto json = services::ProjectLoader::parse_and_validate (
          services::ProjectLoader::get_uncompressed_project_text (template_dir));

        utils::QObjectUniquePtr<Session> project_session;
        run_on_main_thread_blocking ([&] {
          auto session = hooks_.session_factory (project_dir_path);
          deserialize_session (*session, json, name, template_dir);
          // The new project gets an identity of its own
          session->project ()->regenerate_project_id ();
          project_session = std::move (session);
        });
        return project_session;
      })
      .then (
        [this, project_dir_path] (utils::QObjectUniquePtr<Session> session)
          -> utils::QObjectUniquePtr<Session> {
          auto future = services::ProjectSaver::save (
            *session->project (), *session->ui_state (), *session->undo_stack (),
            utils::get_app_version (), project_dir_path, false);
          try
            {
              // waitForFinished() rethrows the error of the save
              future.waitForFinished ();
            }
          catch (...)
            {
              // The session lives in the main thread: its deletion is
              // queued there, and the exception goes on to the
              // onFailed() handlers.
              QMetaObject::invokeMethod (
                this,
                [session_ptr = session.release ()] () { delete session_ptr; });
              throw;
            }
          const auto saved_path =
            utils::Utf8String::from_qstring (future.result ()).to_path ();
          session->set_title (
            utils::Utf8String::from_path (
              utils::io::path_get_basename (saved_path))
              .to_qstring ());
          return session;
        })
      .then (
        this,
        [this, project_dir_path] (
          utils::QObjectUniquePtr<Session> session) -> QString {
          const bool adopted =
            adopt_session (std::move (session), project_dir_path, {});
          return adopted
                   ? utils::Utf8String::from_path (project_dir_path).to_qstring ()
                   : QString{};
        })
      .onFailed (
        this,
        [this] (const ZrythmException &e) -> QString {
          z_warning ("Failed to create project: {}", e.what ());
          Q_EMIT projectLoadingFailed (e.what_string ());
          return QString{};
        })
      .onFailed (this, [this] (const std::exception &e) -> QString {
        z_warning ("Failed to create project: {}", e.what ());
        Q_EMIT projectLoadingFailed (
          tr ("Failed to create the project. See the log for details."));
        return QString{};
      });
  creation_watcher_.setFuture (creation_future_);

  return creation_future_;
}

std::expected<QFuture<QString>, QString>
ActiveSessionManager::load_project (const std::filesystem::path &project_dir)
{
  if (active_session_ != nullptr)
    {
      z_warning ("A project is open; ignoring request to load another one");
      return std::unexpected (
        tr ("A project is already open. Close it before opening another one."));
    }
  if (is_project_operation_in_progress ())
    {
      z_warning (
        "A project load or creation is already in progress, ignoring request");
      return std::unexpected (tr (
        "Another project is already being opened or created. Wait for it "
        "to finish."));
    }

  start_load (project_dir);
  return load_future_;
}

void
ActiveSessionManager::start_load (const std::filesystem::path &project_dir)
{
  z_debug ("Loading project from {}", project_dir);

  auto future =
    QtConcurrent::run ([this, project_dir] (QPromise<QString> &promise) {
      promise.setProgressRange (0, kStageDone);

      nlohmann::json    json;
      utils::Utf8String title;

      try
        {
          // Run the file-loading steps inline instead of via a nested
          // QFuture: progress is reported directly, and no pool thread is
          // held while waiting on a second task
          promise.setProgressValueAndText (
            kStageVerifyDir, tr ("Verifying project directory..."));
          if (promise.isCanceled ())
            return;
          if (!std::filesystem::is_directory (project_dir))
            {
              throw ZrythmException (
                fmt::format (
                  "Project directory does not exist: {}", project_dir));
            }

          promise.setProgressValueAndText (
            kStageReadFile, tr ("Reading project file..."));
          if (promise.isCanceled ())
            return;
          const auto json_str =
            services::ProjectLoader::get_uncompressed_project_text (project_dir);

          promise.setProgressValueAndText (
            kStageParseJson, tr ("Parsing project data..."));
          if (promise.isCanceled ())
            return;
          json = services::ProjectLoader::parse_and_validate (json_str);
          title = services::ProjectLoader::extract_title (json);
        }
      catch (const ZrythmException &e)
        {
          z_warning ("Failed to load project: {}", e.what ());
          Q_EMIT projectLoadingFailed (e.what_string ());
          promise.setException (std::current_exception ());
          return;
        }
      catch (const std::exception &e)
        {
          z_warning ("Failed to load project: {}", e.what ());
          Q_EMIT projectLoadingFailed (
            tr ("Failed to load project data. See the log for details."));
          promise.setException (std::current_exception ());
          return;
        }

      // Run main thread work via invokeMethod
      QMetaObject::invokeMethod (
        this,
        [this, &json, &title, &project_dir, &promise] () {
          try
            {
              const auto report_progress =
                [&promise] (int value, const QString &text) {
                  promise.setProgressValueAndText (value, text);
                };
              // The main event loop is blocked while this lambda runs, so
              // progress updates would only reach the UI after everything
              // finishes. Pump events after the early updates so the dialog
              // repaints before the next step begins (user input is excluded,
              // so the dialog's Cancel button stays inert). Updates from
              // deserialization onwards must not pump: queued plugin editor
              // restores must only run once the new session is active
              const auto report_progress_and_repaint =
                [&report_progress] (int value, const QString &text) {
                  report_progress (value, text);
                  QCoreApplication::processEvents (
                    QEventLoop::ExcludeUserInputEvents);
                };

              report_progress_and_repaint (
                kStageCreateProject, tr ("Creating project..."));
              if (promise.isCanceled ())
                return;

              auto project_session = hooks_.session_factory (project_dir);

              report_progress_and_repaint (
                kStageDeserialize, tr ("Deserializing project data..."));
              if (promise.isCanceled ())
                return;

              deserialize_session (*project_session, json, title);

              report_progress (kStageSetup, tr ("Setting up project..."));
              if (promise.isCanceled ())
                return;

              if (!adopt_session (
                    std::move (project_session), project_dir, report_progress))
                {
                  promise.addResult (QString{});
                  return;
                }

              report_progress (kStageDone, tr ("Project loaded"));
              promise.addResult (
                utils::Utf8String::from_path (project_dir).to_qstring ());
            }
          catch (const ZrythmException &e)
            {
              z_warning ("Failed to load project: {}", e.what ());
              Q_EMIT projectLoadingFailed (e.what_string ());
              promise.setException (std::current_exception ());
            }
          catch (const std::exception &e)
            {
              z_warning ("Failed to load project: {}", e.what ());
              Q_EMIT projectLoadingFailed (
                tr ("Failed to load project data. See the log for details."));
              promise.setException (std::current_exception ());
            }
        },
        Qt::BlockingQueuedConnection);
    });

  load_future_ = future;
  load_watcher_.setFuture (future);

  future.onCanceled (this, [] () {
    z_debug ("Project load cancelled");
    return QString{};
  });
}

std::expected<void, QString>
ActiveSessionManager::replace_active_session (
  const std::filesystem::path &project_dir)
{
  if (active_session_ == nullptr)
    {
      z_warning (
        "No project is open; ignoring request to replace it with another "
        "one");
      return std::unexpected (tr ("No project is open."));
    }
  if (is_project_operation_in_progress ())
    {
      z_warning (
        "A project load, creation or replacement is already in progress; "
        "ignoring request to replace the open project");
      return std::unexpected (tr (
        "Another project is already being opened or created. Wait for it "
        "to finish."));
    }

  // The open project ends for the new one, so the new one must be
  // there first
  QString problem;
  using structure::project::DirectoryContent;
  switch (structure::project::classify_directory (project_dir))
    {
    case DirectoryContent::ContainsProjectFile:
      break;
    case DirectoryContent::NonExistent:
      problem = tr ("'%1' does not exist. The open project stays open.");
      break;
    case DirectoryContent::Unknown:
      problem = tr ("'%1' could not be checked. The open project stays open.");
      break;
    case DirectoryContent::Empty:
    case DirectoryContent::OtherContent:
      problem = tr ("'%1' holds no project file. The open project stays open.");
      break;
    }
  if (!problem.isEmpty ())
    {
      z_warning (
        "The project at '{}' cannot be opened; the open project stays",
        project_dir);
      return std::unexpected (
        problem.arg (utils::Utf8String::from_path (project_dir).to_qstring ()));
    }

  pending_project_dir_ = project_dir;
  // A save or a script run that is in progress queues the slot again
  // when it ends
  QObject::connect (
    active_session_.get (), &Session::savingChanged, this,
    &ActiveSessionManager::loadPendingProject, Qt::QueuedConnection);
  QObject::connect (
    &active_session_->operation_dispatcher ()->environment ().jobs (),
    &operations::JobTracker::jobChanged, this,
    &ActiveSessionManager::loadPendingProject, Qt::QueuedConnection);
  // Both calls are queued. The slot ends the session whose
  // savingChanged() it handles, so it must not run inside that
  // signal, and the request returns before the session ends
  QMetaObject::invokeMethod (
    this, &ActiveSessionManager::loadPendingProject, Qt::QueuedConnection);
  return {};
}

void
ActiveSessionManager::loadPendingProject ()
{
  if (
    !pending_project_dir_.has_value ()
    || (active_session_ != nullptr
        && (active_session_->is_saving ()
            || active_session_->is_running_a_script ())))
    return;

  const auto project_dir = *pending_project_dir_;
  // The pending project still counts as project work in progress, so
  // ending the session emits no projectWorkEnded()
  if (active_session_ != nullptr)
    {
      set_active_session (nullptr);
    }
  start_load (project_dir);
  pending_project_dir_.reset ();
}

void
ActiveSessionManager::report_plugins_failed_to_load (
  structure::project::Project &project)
{
  QStringList failures;
  project.get_registry ().for_each_matching<plugins::Plugin> (
    [&failures] (const plugins::Plugin &plugin) {
      if (
        plugin.instantiationStatus ()
        != plugins::Plugin::InstantiationStatus::Failed)
        return;
      const auto error =
        plugin.instantiationError ().isEmpty ()
          ? tr ("unknown error")
          : plugin.instantiationError ();
      failures.append (
        QStringLiteral ("%1: %2")
          .arg (plugin.get_name ().to_qstring ())
          .arg (error));
    });
  if (!failures.isEmpty ())
    {
      Q_EMIT pluginsFailedToLoad (
        tr ("%n plugin(s) failed to load", nullptr, failures.size ()),
        failures.join (u'\n'));
    }
}

Session *
ActiveSessionManager::active_session () const
{
  return active_session_.get ();
}

void
ActiveSessionManager::set_active_session (Session * session)
{
  if (active_session_.get () == session)
    return;

  assert (session == nullptr || active_session_ == nullptr);

  active_session_.reset ();
  active_session_ = session;
  if (active_session_)
    {
      active_session_->setParent (this);
      QObject::connect (
        active_session_.get (), &Session::savingChanged, this,
        &ActiveSessionManager::reportProjectWorkMayHaveEnded);
      // Queued, so that the callbacks that wait for the end of a job
      // run before a quit that waited for the job goes on
      QObject::connect (
        &active_session_->operation_dispatcher ()->environment ().jobs (),
        &operations::JobTracker::jobChanged, this,
        &ActiveSessionManager::reportProjectWorkMayHaveEnded,
        Qt::QueuedConnection);
    }

  Q_EMIT activeSessionChanged (active_session_.get ());
  // The saves of a session that was destroyed end with it, so a quit
  // that waits for them goes on here.
  reportProjectWorkMayHaveEnded ();
}

bool
ActiveSessionManager::is_project_work_in_progress () const
{
  return is_project_operation_in_progress ()
         || (active_session_ != nullptr
             && (active_session_->is_saving ()
                 || active_session_->is_running_a_script ()));
}

bool
ActiveSessionManager::is_project_operation_in_progress () const
{
  return pending_project_dir_.has_value () || !load_future_.isFinished ()
         || !creation_future_.isFinished ();
}

void
ActiveSessionManager::call_when_project_work_ends (
  QObject *              context,
  std::function<void ()> callback)
{
  assert (context != nullptr);
  if (!is_project_work_in_progress ())
    {
      callback ();
      return;
    }
  QObject::connect (
    this, &ActiveSessionManager::projectWorkEnded, context,
    std::move (callback), Qt::SingleShotConnection);
}

void
ActiveSessionManager::reportProjectWorkMayHaveEnded ()
{
  if (!is_project_work_in_progress ())
    {
      Q_EMIT projectWorkEnded ();
    }
}

} // namespace zrythm::bootstrap
