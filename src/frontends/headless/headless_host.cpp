// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cassert>
#include <chrono>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <utility>

#include "utils/format_qt.h"
#include <fmt/std.h>

#include "bootstrap/active_session_manager.h"
#include "bootstrap/app_scope.h"
#include "bootstrap/application_core.h"
#include "bootstrap/command_line.h"
#include "bootstrap/plugin_manager.h"
#include "bootstrap/session.h"
#include "dsp/dummy_hardware_audio_interface.h"
#include "dsp/dummy_hardware_midi_interface.h"
#include "dsp/itransport.h"
#include "dsp/midi_event_buffer.h"
#include "frontends/headless/headless_host.h"
#include "frontends/scripting/script_service.h"
#include "plugins/plugin.h"
#include "services/clipboard.h"
#include "structure/project/project.h"
#include "structure/tracks/track.h"
#include "structure/tracks/track_processor.h"
#include "utils/backtrace.h"
#include "utils/dsp_context.h"
#include "utils/logger.h"
#include "utils/tracy.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <QCoreApplication>
#include <QPointer>
#include <QTimer>

#include "operations/app_operations.h"
#include "operations/job.h"
#include <backward.hpp>
#include <fmt/format.h>

using namespace Qt::StringLiterals;

namespace zrythm::frontends::headless
{

namespace
{

/**
 * @brief Time between the quit request of a session operation and the
 * start of the quit. It leaves the caller time to send the reply of
 * the request that asked for the quit.
 */
constexpr auto kQuitRequestDelay = std::chrono::milliseconds{ 250 };

/**
 * @brief Longest time a quit waits for the work in progress.
 *
 * Work in progress is a project creation, a project load or a save, or
 * a script run. A quit that waits longer ends the run anyway.
 */
constexpr auto kQuitWaitLimit = std::chrono::seconds{ 30 };

} // namespace

class HeadlessHost::Impl
{
public:
  /**
   * Installs the handlers that print a backtrace when the process
   * crashes.
   */
  std::unique_ptr<backward::SignalHandling> signal_handling_;

  // Destroyed after every member below: they use the objects it owns
  std::unique_ptr<bootstrap::ApplicationCore> application_core_;

  /** The command line of this run. */
  bootstrap::command_line::Request request_;

  /** DSP context (disables denormals) for the main thread. */
  std::unique_ptr<DspContextRAII> dsp_context_;

  /** The audio hardware of the run: a dummy device. */
  std::unique_ptr<dsp::DummyHardwareAudioInterface> hw_audio_interface_;

  /** The MIDI hardware of the run: no device. */
  dsp::DummyHardwareMidiInterface midi_interface_;

  /** In-process clipboard shared across sessions of this headless run. */
  utils::QObjectUniquePtr<services::Clipboard> clipboard_;

  // Members die in reverse declaration order, so the sessions of the
  // manager die before the hardware interfaces and the services of the
  // core that they use
  utils::QObjectUniquePtr<bootstrap::ActiveSessionManager>
    active_session_manager_;

  /**
   * Script file requested with --script, as an absolute path. Empty
   * without the option and once its run was queued or its project
   * failed to open.
   */
  QString script_file_;

  /** Whether the job of the requested script run is in progress. */
  bool script_run_in_progress_{};

  /**
   * EXIT_FAILURE when the requested project failed to load or to be
   * created, a save of the project failed, startup did not end in
   * time, the script requested with --script did not run to its end,
   * or work is still in progress when a quit reaches the quit wait
   * limit.
   */
  int exit_status_{};

  /**
   * Counts from the end of startup to the quit of
   * --quit-after-startup. Null without the option.
   */
  std::unique_ptr<QTimer> quit_timer_;

  /** Whether startup ended. */
  bool startup_finished_{};

  /**
   * Counts from the start of the run to the end of startup.
   * startup_finished() stops it.
   */
  std::unique_ptr<QTimer> startup_limit_timer_;

  /** Whether a quit was requested. Later requests do nothing. */
  bool quit_requested_{};

  /** Whether the quit ended the event loop. */
  bool quit_finished_{};

  /**
   * Counts from the request of a quit to the end of its wait for the
   * work in progress. Null until a quit is requested.
   */
  std::unique_ptr<QTimer> quit_wait_timer_;
};

HeadlessHost::HeadlessHost (
  const bootstrap::command_line::Request &request,
  QObject *                               parent)
    : QObject (parent), impl_ (std::make_unique<Impl> ())
{
  // check_request() accepts the request
  assert (bootstrap::command_line::requests_project (request));

  try
    {
      initialize (request);
    }
  catch (const std::exception &e)
    {
      // Startup can fail before the log exists
      if (!utils::is_logging_initialized ())
        {
          fmt::println (stderr, "Fatal error at startup: {}", e.what ());
        }
      z_critical ("Fatal error at startup: {}", e.what ());
      throw;
    }
}

HeadlessHost::~HeadlessHost ()
{
  utils::stop_tracy ();
}

std::expected<void, QString>
HeadlessHost::check_request (const bootstrap::command_line::Request &request)
{
  if (!bootstrap::command_line::requests_project (request))
    {
      return std::unexpected (tr (
        "Give a project to open or create: --project, a project argument "
        "or --new-project."));
    }
  return {};
}

void
HeadlessHost::initialize (const bootstrap::command_line::Request &request)
{
  impl_->signal_handling_ = utils::Backtrace::init_signal_handlers ();
  impl_->request_ = request;

  utils::start_tracy ();
  utils::set_thread_name ("Main");

  ZoneScopedN ("Headless host initialization");

  impl_->application_core_ = std::make_unique<bootstrap::ApplicationCore> (
    request,
    [this] () -> dsp::ControlRoom::RealtimeFaders {
      if (impl_->active_session_manager_ == nullptr)
        {
          return {};
        }
      auto * session = impl_->active_session_manager_->active_session ();
      if (session == nullptr)
        {
          return {};
        }
      return session->project ()->channel_faders_rt_;
    },
    nullptr);

  // disable denormals on the main thread
  impl_->dsp_context_ = std::make_unique<DspContextRAII> ();

  z_info ("Using the dummy audio and MIDI engine");
  impl_->hw_audio_interface_ =
    std::make_unique<dsp::DummyHardwareAudioInterface> ();
  impl_->clipboard_ = utils::make_qobject_unique<services::Clipboard> ();

  impl_->active_session_manager_ = utils::make_qobject_unique<
    bootstrap::ActiveSessionManager> (
    bootstrap::ActiveSessionManager::HostHooks{
      .session_factory =
        [this] (const std::filesystem::path &project_dir) {
          return make_session (project_dir);
        },
      .session_preparer = nullptr },
    this);
  auto * manager = impl_->active_session_manager_.get ();

  // A requested project that does not open ends the run with a failure
  QObject::connect (
    manager, &bootstrap::ActiveSessionManager::projectLoadingFailed, this,
    [this] (const QString &) {
      impl_->exit_status_ = EXIT_FAILURE;
      request_quit ();
    });
  QObject::connect (
    manager, &bootstrap::ActiveSessionManager::pluginsFailedToLoad, this,
    [] (const QString &title, const QString &detail) {
      z_warning ("{}\n{}", title, detail);
    });
  QObject::connect (
    QCoreApplication::instance (), &QCoreApplication::aboutToQuit, this,
    [] () { z_info ("Shutting down..."); });

  if (request.script_file)
    {
      impl_->script_file_ =
        utils::Utf8String::from_path (*request.script_file).to_qstring ();
      setup_script_run ();
    }
  start_startup_limit ();
  if (request.quit_after_startup)
    {
      setup_quit_after_startup ();
    }

  // The event loop starts the run
  QTimer::singleShot (0, this, &HeadlessHost::open_requested_project);
}

utils::QObjectUniquePtr<bootstrap::Session>
HeadlessHost::make_session (const std::filesystem::path &project_dir)
{
  auto &core = *impl_->application_core_;
  auto &plugin_manager = core.plugin_manager ();
  auto  project = std::make_unique<structure::project::Project> (
    core.app_settings (), [project_dir] () { return project_dir; },
    *impl_->hw_audio_interface_, impl_->midi_interface_,
    plugin_manager.get_format_manager (),
    [] (plugins::Plugin &) -> std::unique_ptr<plugins::PluginHostWindow> {
      return nullptr;
    },
    *core.control_room ().metronome (), *core.control_room ().monitorFader (),
    *plugin_manager.getPluginDescriptors (), plugin_manager.get_lv2_world ());
  // The host records nothing
  project->install_recording_callback (
    [] (
      const structure::tracks::TrackUuid &, units::sample_t,
      const dsp::ITransport &, const dsp::MidiEventBuffer *,
      std::optional<structure::tracks::TrackProcessor::ConstStereoPortPair>,
      units::sample_u32_t) { });
  auto session = utils::make_qobject_unique<bootstrap::Session> (
    core.app_settings (), core.app_scope ().registry (), *impl_->clipboard_,
    std::move (project),
    bootstrap::Session::HostHooks{
      .selection_provider = nullptr,
      .status_message_sink =
        [] (const utils::Utf8String &message) { z_info ("{}", message); },
      .quit_request = quit_request (),
      .load_request = [this] (const std::filesystem::path &replacement_dir)
        -> std::expected<void, QString> {
        return impl_->active_session_manager_->replace_active_session (
          replacement_dir);
      },
      .script_run_starter =
        frontends::scripting::make_script_run_starter (core.script_service ()),
      .script_check_request = frontends::scripting::make_script_check_request () },
    *plugin_manager.getPluginDescriptors ());
  // A save that fails ends the run with a failure
  QObject::connect (
    session.get (), &bootstrap::Session::saveFailed, this,
    [this] (const QString &) { impl_->exit_status_ = EXIT_FAILURE; });
  return session;
}

void
HeadlessHost::open_requested_project ()
{
  const auto &request = impl_->request_;
  auto *      manager = impl_->active_session_manager_.get ();
  // check_request() admits a request that names a project to open or
  // to create
  if (request.new_project_parent_dir)
    {
      // The project name is also the name of the project directory
      auto result = manager->create_project (
        *request.new_project_parent_dir, u8"Untitled Project",
        request.new_project_template_dir.value_or (std::filesystem::path{}));
      if (!result)
        {
          z_warning ("Project creation refused: {}", result.error ());
          impl_->exit_status_ = EXIT_FAILURE;
          request_quit ();
        }
      return;
    }

  auto result = manager->load_project (*request.project_to_open);
  if (!result)
    {
      z_warning ("Project load refused: {}", result.error ());
      impl_->exit_status_ = EXIT_FAILURE;
      request_quit ();
    }
}

void
HeadlessHost::setup_script_run ()
{
  auto * manager = impl_->active_session_manager_.get ();
  QObject::connect (
    manager, &bootstrap::ActiveSessionManager::projectLoadingFailed, this,
    [this] (const QString &) {
      if (impl_->script_file_.isEmpty ())
        {
          return;
        }
      z_warning (
        "The project did not load, so the script '{}' was not run",
        std::exchange (impl_->script_file_, QString{}));
    });
  // The requested project is open: the work of the command line runs
  // against it from here
  // TODO: project conversion and render attach here, like the script
  QObject::connect (
    manager, &bootstrap::ActiveSessionManager::projectLoaded, this,
    [this] (bootstrap::Session * session) {
      if (impl_->script_file_.isEmpty ())
        {
          return;
        }
      const auto script_file =
        utils::Utf8String::from_qstring (
          std::exchange (impl_->script_file_, QString{}))
          .to_path ();
      // The run is queued, so the load returns and the session is
      // active when the script runs
      QTimer::singleShot (
        0, this,
        [this, session_guard = QPointer<bootstrap::Session> (session),
         script_file] {
          if (session_guard == nullptr)
            {
              z_warning (
                "The project closed before the script '{}' could run",
                script_file);
              impl_->exit_status_ = EXIT_FAILURE;
              return;
            }
          run_requested_script (*session_guard, script_file);
        });
    });
}

void
HeadlessHost::run_requested_script (
  bootstrap::Session          &session,
  const std::filesystem::path &script_file)
{
  // app.run_script takes the source of the script, so the host reads
  // the file
  auto source = frontends::scripting::read_script_source (script_file);
  if (!source.has_value ())
    {
      z_warning (
        "script file '{}' could not be read: {}",
        utils::Utf8String::from_path (script_file).view (),
        source.error ().view ());
      impl_->exit_status_ = EXIT_FAILURE;
      request_quit ();
      quit_when_work_ends ();
      return;
    }

  auto      &dispatcher = *session.operation_dispatcher ();
  const auto report = dispatcher.invoke (
    operations::app_run_script_operation (),
    utils::Utf8String::from_utf8_encoded_string (*source),
    std::optional{ utils::Utf8String::from_path (script_file.filename ()) });
  // A run that ended inside the call carries no job
  if (report.refused () || !report.job.has_value ())
    {
      finish_script_run (report, script_file);
      return;
    }
  impl_->script_run_in_progress_ = true;
  operations::call_when_job_ends (
    dispatcher.environment ().jobs (), report.job->id, *this,
    [this, script_file] (const operations::OperationReport &ended) {
      impl_->script_run_in_progress_ = false;
      finish_script_run (ended, script_file);
    });
}

void
HeadlessHost::finish_script_run (
  const operations::OperationReport &report,
  const std::filesystem::path       &script_file)
{
  if (report.failed () || report.refused ())
    {
      // the message names the script, the line and the reason
      z_warning ("{}", report.message);
      impl_->exit_status_ = EXIT_FAILURE;
    }
  else
    {
      z_info (
        "{}",
        utils::Utf8String::from_qstring (
          tr ("script '%1' ran to its end")
            .arg (
              utils::Utf8String::from_path (script_file.filename ()).to_qstring ()))
          .view ());
    }
  // The end of the script ends the run. The second call goes on with
  // a quit that waited for the outcome.
  request_quit ();
  quit_when_work_ends ();
}

void
HeadlessHost::start_startup_limit ()
{
  impl_->startup_limit_timer_ = std::make_unique<QTimer> ();
  impl_->startup_limit_timer_->setSingleShot (true);
  QObject::connect (
    impl_->startup_limit_timer_.get (), &QTimer::timeout, this,
    &HeadlessHost::startup_time_limit_reached);
  impl_->startup_limit_timer_->start (
    bootstrap::command_line::kStartupTimeLimit);

  // Startup ends when the requested project is open
  QObject::connect (
    impl_->active_session_manager_.get (),
    &bootstrap::ActiveSessionManager::projectLoaded, this,
    [this] (bootstrap::Session *) { startup_finished (); });
}

void
HeadlessHost::setup_quit_after_startup ()
{
  z_info (
    "Quitting {} seconds after startup",
    bootstrap::command_line::kQuitAfterStartupDelay.count ());

  impl_->quit_timer_ = std::make_unique<QTimer> ();
  impl_->quit_timer_->setSingleShot (true);
  QObject::connect (
    impl_->quit_timer_.get (), &QTimer::timeout, this,
    &HeadlessHost::request_quit);
}

void
HeadlessHost::startup_finished ()
{
  if (impl_->startup_finished_)
    {
      return;
    }
  impl_->startup_finished_ = true;
  impl_->startup_limit_timer_->stop ();
  if (impl_->quit_timer_ != nullptr)
    {
      impl_->quit_timer_->start (
        bootstrap::command_line::kQuitAfterStartupDelay);
    }
}

void
HeadlessHost::startup_time_limit_reached ()
{
  z_warning (
    "Startup did not finish within {} seconds",
    bootstrap::command_line::kStartupTimeLimit.count ());
  impl_->exit_status_ = EXIT_FAILURE;
  request_quit ();
}

void
HeadlessHost::request_quit ()
{
  if (impl_->quit_requested_)
    {
      return;
    }
  impl_->quit_requested_ = true;
  // The teardown of the run destroys the project, which a creation, a
  // load or a save still uses on another thread.
  impl_->quit_wait_timer_ = std::make_unique<QTimer> ();
  impl_->quit_wait_timer_->setSingleShot (true);
  QObject::connect (
    impl_->quit_wait_timer_.get (), &QTimer::timeout, this, [this] {
      z_warning (
        "The work in progress did not end within {} seconds; quitting "
        "anyway",
        kQuitWaitLimit.count ());
      impl_->exit_status_ = EXIT_FAILURE;
      finish_quit ();
    });
  impl_->quit_wait_timer_->start (kQuitWaitLimit);
  quit_when_work_ends ();
}

void
HeadlessHost::quit_when_work_ends ()
{
  // The end of the script run calls this again
  if (
    impl_->script_run_in_progress_
    || impl_->application_core_->script_service ().running ())
    {
      return;
    }
  impl_->active_session_manager_->call_when_project_work_ends (this, [this] {
    finish_quit ();
  });
}

void
HeadlessHost::finish_quit ()
{
  if (impl_->quit_finished_)
    {
      return;
    }
  impl_->quit_finished_ = true;
  if (impl_->quit_wait_timer_ != nullptr)
    {
      impl_->quit_wait_timer_->stop ();
    }
  z_info ("Quitting with exit status {}", impl_->exit_status_);
  QCoreApplication::exit (impl_->exit_status_);
}

zrythm::operations::QuitRequest
HeadlessHost::quit_request () const
{
  return [this] {
    QTimer::singleShot (kQuitRequestDelay, this, &HeadlessHost::request_quit);
  };
}

} // namespace zrythm::frontends::headless
