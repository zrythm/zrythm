// SPDX-FileCopyrightText: © 2018-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "zrythm-config.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <ranges>
#include <utility>

#include "utils/format_qt.h"
#include <fmt/std.h>

#include "bootstrap/application_core.h"
#include "bootstrap/command_line.h"
#include "dsp/dummy_hardware_audio_interface.h"
#include "dsp/juce_hardware_audio_interface.h"
#include "frontends/gui/backend/offscreen_qml_scene.h"
#include "frontends/gui/backend/script_runner.h"
#include "frontends/scripting/script_service.h"
#include "structure/project/project_directory.h"
#include "utils/backtrace.h"
#include "utils/directory_manager.h"
#include "utils/dsp_context.h"
#include "utils/exceptions.h"
#include "utils/format_juce.h"
#include "utils/qt.h"
#include "utils/tracy.h"
#include "utils/utf8_string.h"
#include "utils/version.h"

#include <QEvent>
#include <QFileOpenEvent>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QLocalSocket>
#include <QMessageBox>
#include <QPalette>
#include <QPointer>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlProperty>
#include <QQuickStyle>
#include <QTimer>
#include <QTranslator>
#include <QWindow>

// FIXME: temporarily disabled - engine-process not currently used
// #include "engine-process/ipc_message.h"

#include "zrythm_application.h"
#include <backward.hpp>

using namespace zrythm;
using namespace zrythm::frontends::gui;
using namespace Qt::StringLiterals;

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
 * a script run. A quit that waits longer ends the application anyway.
 */
constexpr auto kQuitWaitLimit = std::chrono::seconds{ 30 };

} // namespace

class ZrythmApplication::Impl
{
public:
  std::unique_ptr<backward::SignalHandling> signal_handling_;

  // Destroyed after every member below: they use the objects it owns
  std::unique_ptr<bootstrap::ApplicationCore> application_core_;

  /** The command line of this run. */
  bootstrap::command_line::Request request_;

  utils::QObjectUniquePtr<QLocalSocket> socket_;

  // members die in reverse declaration order, so the runner dies
  // before the center and the service it uses
  utils::QObjectUniquePtr<NotificationCenter> notification_center_;
  utils::QObjectUniquePtr<ScriptRunner>       script_runner_;
  utils::QObjectUniquePtr<TranslationManager> translation_manager_;
  utils::QObjectUniquePtr<ProjectManager>     project_manager_;
  utils::QObjectUniquePtr<FileSystemModel>    file_system_model_;

  utils::QObjectUniquePtr<ChordPresetManager> chord_preset_manager_;

  utils::QObjectUniquePtr<QProcess> engine_process_;

  utils::QObjectUniquePtr<QQmlApplicationEngine> qml_engine_;

  utils::QObjectUniquePtr<QTranslator> translator_;

  std::shared_ptr<frontends::gui::backend::DeviceManager> device_manager_;

  std::unique_ptr<dsp::IHardwareAudioInterface> hw_audio_interface_;

  /** DSP context (disables denormals) for the main thread. */
  std::unique_ptr<DspContextRAII> dsp_context_;

  /**
   * Parent directory of the project requested with --new-project. Empty
   * without the request and once the creation started.
   */
  QString new_project_parent_dir_;

  /**
   * Directory of the template for the project requested with
   * --new-project, given with --new-project-with-template. Empty without
   * the option and once the creation started.
   */
  QString new_project_template_dir_;

  /**
   * Script file requested with --script, as an absolute path. Empty
   * without the option and once its run was queued or its project
   * failed to load.
   */
  QString script_file_;

  /**
   * EXIT_FAILURE when a project load or creation failed, startup timed
   * out, the script requested with --script did not run to its end, or
   * work is still in progress when a quit reaches the quit wait limit.
   */
  int exit_status_{};

  /**
   * Counts from the end of startup to the quit of
   * --quit-after-startup. Null without the option.
   */
  std::unique_ptr<QTimer> quit_timer_;

  /** Whether startup ended under --quit-after-startup. */
  bool startup_finished_{};

  /**
   * Counts from the start of the application to the end of startup
   * under --quit-after-startup. Null without the option.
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

ZrythmApplication::ZrythmApplication (int &argc, char ** argv)
    : QApplication (argc, argv), impl_ (std::make_unique<Impl> ())
{
  try
    {
      initialize ();
    }
  catch (const std::exception &e)
    {
      // Startup can fail before the log exists
      if (!zrythm::utils::is_logging_initialized ())
        {
          fmt::println (stderr, "Fatal error at startup: {}", e.what ());
        }
      z_critical ("Fatal error at startup: {}", e.what ());
      // ZRYTHM_FATAL_DIALOG=0 skips the dialog (e.g. headless runs)
      if (qgetenv ("ZRYTHM_FATAL_DIALOG") != "0")
        {
          QMessageBox::critical (
            nullptr, tr ("Fatal Error"), QString::fromUtf8 (e.what ()));
        }
      throw;
    }
}

void
ZrythmApplication::initialize ()
{
  // install signal handlers
  impl_->signal_handling_ = utils::Backtrace::init_signal_handlers ();

  // Parsed before anything below is created: --help, --version and an
  // invalid command line exit here
  const auto request = bootstrap::command_line::parse (*this);

  setApplicationDisplayName (u"Zrythm"_s);

  // Baked PNG sizes serve the sizes title bars and task bars request; the
  // SVG covers any other size
  QIcon app_icon;
  for (const int size : { 16, 22, 24, 32, 48, 64, 128, 256 })
    {
      app_icon.addFile (
        QStringLiteral (":/qt/qml/Zrythm/icons/zrythm-dark/png/zrythm-%1.png")
          .arg (size));
    }
  app_icon.addFile (
    QStringLiteral (":/qt/qml/Zrythm/icons/zrythm-dark/zrythm.svg"));
  setWindowIcon (app_icon);

  zrythm::utils::start_tracy ();
  zrythm::utils::set_thread_name ("Main");

  ZoneScopedN ("App initialization");

  impl_->application_core_ = std::make_unique<bootstrap::ApplicationCore> (
    request,
    [this] () -> dsp::ControlRoom::RealtimeFaders {
      if (!impl_->project_manager_)
        {
          return {};
        }
      auto * project_session = impl_->project_manager_->activeSession ();
      if (project_session == nullptr)
        {
          return {};
        }
      return project_session->project ()->channel_faders_rt_;
    },
    nullptr);
  apply_command_line (request);

  impl_->chord_preset_manager_ =
    utils::make_qobject_unique<ChordPresetManager> (this);

  impl_->notification_center_ =
    utils::make_qobject_unique<NotificationCenter> (this);
  impl_->script_runner_ = utils::make_qobject_unique<ScriptRunner> (
    *impl_->notification_center_, this);
  impl_->project_manager_ = utils::make_qobject_unique<ProjectManager> (
    impl_->application_core_->app_settings (), this);
  if (impl_->request_.script_file)
    {
      setup_script_run ();
    }

  // The connection context makes the posts run on the GUI thread (the
  // loading-failure signal is also emitted from worker threads)
  QObject::connect (
    impl_->project_manager_.get (), &ProjectManager::projectLoadingFailed,
    impl_->notification_center_.get (),
    [center = impl_->notification_center_.get ()] (const QString &message) {
      center->postCritical (tr ("Project Loading Failed"), message);
    });
  QObject::connect (
    impl_->project_manager_.get (), &ProjectManager::pluginsFailedToLoad,
    impl_->notification_center_.get (),
    [center = impl_->notification_center_.get ()] (
      const QString &title, const QString &detail) {
      center->postWarning (title, detail);
    });
  QObject::connect (
    impl_->project_manager_.get (), &ProjectManager::projectLoadingFailed, this,
    [this] (const QString &) { impl_->exit_status_ = EXIT_FAILURE; });
  // A quit that waits for a script run goes on when the run ended
  QObject::connect (
    impl_->script_runner_.get (), &ScriptRunner::runningChanged, this, [this] {
      if (impl_->quit_requested_ && !impl_->script_runner_->running ())
        {
          quit_when_work_ends ();
        }
    });
  QObject::connect (
    this, &QCoreApplication::aboutToQuit, this,
    &ZrythmApplication::onAboutToQuit);
  if (impl_->request_.quit_after_startup)
    {
      setup_quit_after_startup ();
    }
  impl_->translation_manager_ = utils::make_qobject_unique<TranslationManager> (
    impl_->application_core_->app_settings (), this);
  impl_->file_system_model_ = utils::make_qobject_unique<FileSystemModel> (this);

  launch_engine_process ();

  // disable denormals on the main thread
  impl_->dsp_context_ = std::make_unique<DspContextRAII> ();

  setup_device_manager ();

  setup_ui ();

  constexpr const char * copyright_line =
    "Copyright (C) " COPYRIGHT_YEARS " " COPYRIGHT_NAME;
  const auto ver = utils::get_app_version_string (false);
  std::cout
    << "\n==============================================================\n\n"
    << utils::Utf8String::from_qstring (format_qstr (
         QObject::tr (
           "{}-{}\n{}\n\n"
           "{} comes with ABSOLUTELY NO WARRANTY!\n\n"
           "This is free software, and you are welcome to redistribute it\n"
           "under certain conditions. See the file 'COPYING' for details.\n\n"
           "Write comments and bugs to {}\n"
           "Support this project at {}\n\n"),
         PROGRAM_NAME, ver, copyright_line, PROGRAM_NAME, ISSUE_TRACKER_URL,
         "https://liberapay.com/Zrythm"))
    << "==============================================================\n\n";

  z_info ("Running Zrythm in '{}'", QDir::currentPath ());

  // TODO: install signal handlers

  // Schedule the post-exec initialization
  QTimer::singleShot (0, this, &ZrythmApplication::post_exec_initialization);
}

void
ZrythmApplication::post_exec_initialization ()
{
  // The creation ends through projectLoaded or projectLoadingFailed
  const auto new_project_parent_dir =
    std::exchange (impl_->new_project_parent_dir_, QString{});
  const auto new_project_template_dir =
    std::exchange (impl_->new_project_template_dir_, QString{});
  if (!new_project_parent_dir.isEmpty ())
    {
      // The project name is also the name of the project directory
      impl_->project_manager_->createNewProject (
        QUrl::fromLocalFile (new_project_parent_dir), u"Untitled Project"_s,
        new_project_template_dir);
    }

  setup_ipc ();

  // With no requested project, the first event loop iteration ends
  // startup
  if (
    impl_->quit_timer_
    && !bootstrap::command_line::requests_project (impl_->request_))
    {
      startupFinished ();
    }
}

void
ZrythmApplication::setup_quit_after_startup ()
{
  z_info (
    "Quitting {} seconds after startup; a project was requested: {}",
    bootstrap::command_line::kQuitAfterStartupDelay.count (),
    bootstrap::command_line::requests_project (impl_->request_));

  impl_->quit_timer_ = std::make_unique<QTimer> ();
  impl_->quit_timer_->setSingleShot (true);
  QObject::connect (
    impl_->quit_timer_.get (), &QTimer::timeout, this,
    &ZrythmApplication::request_quit);

  impl_->startup_limit_timer_ = std::make_unique<QTimer> ();
  impl_->startup_limit_timer_->setSingleShot (true);
  QObject::connect (
    impl_->startup_limit_timer_.get (), &QTimer::timeout, this,
    &ZrythmApplication::startupTimeLimitReached);
  impl_->startup_limit_timer_->start (
    bootstrap::command_line::kStartupTimeLimit);

  // Startup ends when the requested project is loaded or refused
  auto * project_manager = impl_->project_manager_.get ();
  QObject::connect (
    project_manager, &ProjectManager::projectLoaded, this,
    [this] (ProjectSession *) { startupFinished (); });
  QObject::connect (
    project_manager, &ProjectManager::projectLoadingFailed, this,
    [this] (const QString &) { startupFinished (); });
}

void
ZrythmApplication::startupFinished ()
{
  if (impl_->startup_finished_)
    {
      return;
    }
  impl_->startup_finished_ = true;
  impl_->startup_limit_timer_->stop ();
  impl_->quit_timer_->start (bootstrap::command_line::kQuitAfterStartupDelay);
}

void
ZrythmApplication::startupTimeLimitReached ()
{
  z_warning (
    "Startup did not finish within {} seconds",
    bootstrap::command_line::kStartupTimeLimit.count ());
  impl_->exit_status_ = EXIT_FAILURE;
  request_quit ();
}

void
ZrythmApplication::request_quit ()
{
  if (impl_->quit_requested_)
    {
      return;
    }
  impl_->quit_requested_ = true;
  // The teardown of the application destroys the project, which a
  // creation, a load or a save still uses on another thread.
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
ZrythmApplication::quit_when_work_ends ()
{
  // runningChanged() makes this call again when the run ended
  if (impl_->script_runner_->running ())
    {
      return;
    }
  impl_->project_manager_->call_when_project_work_ends (this, [this] {
    finish_quit ();
  });
}

void
ZrythmApplication::finish_quit ()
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
ZrythmApplication::quit_request () const
{
  return [this] {
    QTimer::singleShot (
      kQuitRequestDelay, this, &ZrythmApplication::request_quit);
  };
}

bootstrap::Session::ProjectLoadRequest
ZrythmApplication::load_request ()
{
  return
    [this] (const std::filesystem::path &project_dir)
      -> std::expected<void, QString> {
      // The request is queued: the hook returns before the open project
      // ends
      QTimer::singleShot (
        0, this,
        [this,
         directory = utils::Utf8String::from_path (project_dir).to_qstring ()] {
          setPendingProjectFile (directory);
        });
      return {};
    };
}

operations::ScriptRunStarter
ZrythmApplication::script_run_starter () const
{
  return frontends::scripting::make_script_run_starter (
    impl_->application_core_->script_service ());
}

void
ZrythmApplication::setup_device_manager ()
{
  const bool dummy_engine = dummyEngine ();
  const auto filepath =
    utils::Utf8String::from_path (
      impl_->application_core_->user_directories ().data_dir ()
      / u8"device_setup.xml")
      .to_juce_file ();
  impl_->device_manager_ = std::make_shared<
    frontends::gui::backend::DeviceManager> (
    [filepath] () -> std::unique_ptr<juce::XmlElement> {
      auto xml = juce::parseXML (filepath);
      if (xml)
        {
          z_info (
            "Successfully parsed device setup XML contents from {}", filepath);
          z_debug ("Parsed contents:\n{}", xml->toString ());
          return xml;
        }
      z_info (
        "No valid device setup XML found at {}: using default devices",
        filepath);
      return nullptr;
    },
    [filepath] (const juce::XmlElement &el) {
      const auto str = utils::Utf8String::from_juce_string (el.toString ());
      z_debug ("Audio/MIDI device setup:\n{}", str);
      if (el.writeTo (filepath))
        {
          z_info ("Saved audio/MIDI device setup to: {}", filepath);
        }
      else
        {
          z_warning ("Failed to write device setup file: {}", filepath);
        }
    },
    dummy_engine
      ? backend::DeviceManager::DeviceMode::None
      : backend::DeviceManager::DeviceMode::Hardware);

  if (dummy_engine)
    {
      z_info ("Using the dummy audio and MIDI engine");
      impl_->hw_audio_interface_ =
        std::make_unique<dsp::DummyHardwareAudioInterface> ();
      return;
    }

  try
    {
      impl_->device_manager_->initialize (2, 2, true);
      if (impl_->device_manager_->availableAudioInputs ().isEmpty ())
        {
          // Posting before the UI exists is safe: the notification area
          // presents unpresented notifications on creation
          impl_->notification_center_->postWarning (
            tr ("No Audio Inputs"),
            tr (
              "No audio input devices were found. Playback will work, "
              "but audio recording will be disabled."));
        }
    }
  catch (const utils::ZrythmException &e)
    {
      // Posting before the UI exists is safe: the notification area
      // presents unpresented critical notifications on creation
      impl_->notification_center_->postCritical (
        tr ("Audio Device Initialization Failed"),
        e.what_string ().to_qstring ());
    }

  // Create hardware audio interface wrapper
  impl_->hw_audio_interface_ =
    dsp::JuceHardwareAudioInterface::create (impl_->device_manager_);
}

void
ZrythmApplication::apply_command_line (
  const bootstrap::command_line::Request &request)
{
  impl_->request_ = request;
  if (request.project_to_open)
    {
      set_pending_project_directory (
        utils::Utf8String::from_path (*request.project_to_open).to_qstring ());
    }
  if (request.new_project_parent_dir)
    {
      impl_->new_project_parent_dir_ =
        utils::Utf8String::from_path (*request.new_project_parent_dir)
          .to_qstring ();
    }
  if (request.new_project_template_dir)
    {
      impl_->new_project_template_dir_ =
        utils::Utf8String::from_path (*request.new_project_template_dir)
          .to_qstring ();
    }
  if (request.script_file)
    {
      impl_->script_file_ =
        utils::Utf8String::from_path (*request.script_file).to_qstring ();
    }
}

void
ZrythmApplication::setup_script_run ()
{
  QObject::connect (
    impl_->project_manager_.get (), &ProjectManager::projectLoadingFailed, this,
    [this] (const QString &) {
      if (impl_->script_file_.isEmpty ())
        {
          return;
        }
      z_warning (
        "The project did not load, so the script '{}' was not run",
        std::exchange (impl_->script_file_, QString{}));
    });
  QObject::connect (
    impl_->project_manager_.get (), &ProjectManager::projectLoaded, this,
    [this] (ProjectSession * session) {
      if (impl_->script_file_.isEmpty ())
        {
          return;
        }
      const auto script_file =
        utils::Utf8String::from_qstring (
          std::exchange (impl_->script_file_, QString{}))
          .to_path ();
      // The run is queued: the load returns and the project window
      // joins its views to the session before the script runs
      QTimer::singleShot (
        0, this,
        [this, session_guard = QPointer<ProjectSession> (session), script_file] {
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
ZrythmApplication::run_requested_script (
  ProjectSession              &session,
  const std::filesystem::path &script_file)
{
  impl_->script_runner_->runFile (
    *session.operationDispatcher (), script_file,
    [this] (const operations::OperationReport &report) {
      if (!report.applied ())
        {
          impl_->exit_status_ = EXIT_FAILURE;
        }
    });
}

void
ZrythmApplication::setPendingProjectFile (const QString &path)
{
  if (path.isEmpty ())
    return;

  // ProjectManager::loadProject() expects a project directory, so resolve
  // .zpj files to their parent directory
  set_pending_project_directory (
    utils::Utf8String::from_path (
      structure::project::resolve_project_directory (
        utils::Utf8String::from_qstring (path).to_path ()))
      .to_qstring ());
}

void
ZrythmApplication::set_pending_project_directory (const QString &directory)
{
  if (directory == pending_project_file_)
    return;

  z_info ("Project to open: {}", directory);
  pending_project_file_ = directory;
  Q_EMIT pendingProjectFileChanged (pending_project_file_);
}

QString
ZrythmApplication::pendingProjectFile () const
{
  return pending_project_file_;
}

bool
ZrythmApplication::startupProjectRequested () const
{
  return bootstrap::command_line::requests_project (impl_->request_);
}

QString
ZrythmApplication::takePendingProjectFile ()
{
  const auto path = pending_project_file_;
  if (path.isEmpty ())
    return path;
  pending_project_file_.clear ();
  Q_EMIT pendingProjectFileChanged (pending_project_file_);
  return path;
}

bool
ZrythmApplication::event (QEvent * event)
{
  // handle file-open requests from the OS (eg, double-clicking a .zpj file
  // on macOS)
  if (event->type () == QEvent::FileOpen)
    {
      auto * file_open_event = static_cast<QFileOpenEvent *> (event);
      setPendingProjectFile (file_open_event->file ());
      return true;
    }
  // A quit that asks the application, as the close of the last window
  // and the Quit item of macOS do, waits for the project work in
  // progress like every quit. The windows close first, as
  // QGuiApplication does for the event: a window that refuses to close
  // holds the quit back.
  if (event->type () == QEvent::Quit)
    {
      for (auto * window : QGuiApplication::topLevelWindows ())
        {
          // A closed window has no platform window
          if (window->handle () != nullptr && !window->close ())
            {
              event->ignore ();
              return true;
            }
        }
      // The event loop is left by request_quit(), with the exit status
      // of the application
      event->ignore ();
      request_quit ();
      return true;
    }
  return QApplication::event (event);
}

void
ZrythmApplication::setup_ui ()
{
  // QQuickStyle::setStyle ("Imagine");
  QIcon::setThemeName (u"dark"_s);

  // note: this is the system palette - different from qtquick palette
  // it's just used to set the window frame color
  QPalette native_palette;
  native_palette.setColor (QPalette::Window, QColor (32, 32, 32));
  native_palette.setColor (QPalette::WindowText, Qt::white);
  native_palette.setColor (QPalette::Base, QColor (55, 55, 55));
  native_palette.setColor (QPalette::AlternateBase, QColor (45, 45, 45));
  native_palette.setColor (QPalette::ToolTipBase, Qt::white);
  native_palette.setColor (QPalette::ToolTipText, Qt::white);
  native_palette.setColor (QPalette::Text, Qt::white);
  native_palette.setColor (QPalette::Button, QColor (55, 55, 55));
  native_palette.setColor (QPalette::ButtonText, Qt::white);
  native_palette.setColor (QPalette::BrightText, Qt::red);
  native_palette.setColor (QPalette::Link, QColor (42, 130, 218));
  native_palette.setColor (QPalette::Highlight, QColor (42, 130, 218));
  native_palette.setColor (QPalette::HighlightedText, Qt::black);
  setPalette (native_palette);

  // Some text resolves against the application font instead of the style
  // template fonts, for example labels that override only the size or the
  // weight. Set the bundled Noto Sans as the application font so such text
  // does not depend on the platform default font being installed. The
  // platform font size is kept.
  const int noto_sans_id = QFontDatabase::addApplicationFont (QStringLiteral (
    ":/qt/qml/Zrythm/fonts/NotoSans-VariableFont_wdth_wght.ttf"));
  const QStringList noto_sans_families =
    noto_sans_id != -1
      ? QFontDatabase::applicationFontFamilies (noto_sans_id)
      : QStringList{};
  if (noto_sans_families.isEmpty ())
    {
      z_warning ("failed to load the bundled Noto Sans font");
    }
  else
    {
      QFont application_font = font ();
      application_font.setFamilies (noto_sans_families);
      setFont (application_font);
    }

  // Set font scaling TODO (if needed)
  // QSettings settings;
  // double fontScale = settings.value ("UI/General/font-scale", 1.0).toDouble
  // ();

  /* prepend freedesktop system icons to search path, just in case */
  auto &dir_mgr = get_directory_manager ();
  auto  parent_datadir =
    dir_mgr.get_dir (DirectoryManager::DirectoryType::SYSTEM_PARENT_DATADIR);
  auto freedesktop_icon_theme_dir = parent_datadir / "icons";

  auto prepend_icon_theme_search_path = [] (const std::filesystem::path &path) {
    QIcon::themeSearchPaths ().prepend (
      utils::Utf8String::from_path (path).to_qstring ());
    z_debug ("added icon theme search path: {}", path);
  };

  prepend_icon_theme_search_path (freedesktop_icon_theme_dir);

  /* prepend zrythm system icons to search path */
  {
    const auto system_icon_theme_dir = dir_mgr.get_dir (
      DirectoryManager::DirectoryType::SYSTEM_THEMES_ICONS_DIR);
    prepend_icon_theme_search_path (system_icon_theme_dir);
  }

  /* prepend user custom icons to search path */
  {
    auto user_icon_theme_dir =
      dir_mgr.get_dir (DirectoryManager::DirectoryType::USER_THEMES_ICONS);
    prepend_icon_theme_search_path (user_icon_theme_dir);
  }

  // icon theme
  QIcon::setThemeName (u"zrythm-dark"_s);

  // KDDockWidgets::initFrontend (KDDockWidgets::FrontendType::QtQuick);

  // not needed - done in Style.qml - but kept for reference
#if 0
  // fonts
  int fontId = QFontDatabase::addApplicationFont (
    u":/qt/qml/Zrythm/fonts/NotoSansJP-VariableFont_wght.ttf"_s);
  if (fontId == -1)
    {
      z_warning ("Failed to load custom font!");
    }
#endif

  // Create and show the main window
  impl_->qml_engine_ = utils::make_qobject_unique<QQmlApplicationEngine> (this);
  // Plugin window header bars share the main engine so their QML follows
  // runtime theme changes (QML singletons are per-engine)
  set_plugin_header_qml_engine (impl_->qml_engine_.get ());
  // KDDockWidgets::QtQuick::Platform::instance ()->setQmlEngine (&engine);

  // ${RESOURCE_PREFIX} from CMakeLists.txt
  // allows loading QML modules from qrc
  // skips plugin loading for modules found in qrc
  // qml_engine_->addImportPath (":/org.zrythm/imports/");

  // hints:
  // always load from qrc
  // files in qrc are pre-compiled
  // files in host file system are compiled at runtime
  // ${RESOURCE_PREFIX}/${URI}
  // const QUrl url (u"qrc:/qt/qml/Zrythm/DemoView.qml"_s);
  const QUrl url (u"qrc:/qt/qml/Zrythm/Greeter.qml"_s);
  impl_->qml_engine_->load (url);
  // qml_engine_->loadFromModule ("Zrythm", "greeter");

  if (impl_->qml_engine_->rootObjects ().isEmpty ())
    {
      throw utils::ZrythmException (
        fmt::format ("Failed to load the QML file {}", url.toString ()));
    }

  z_debug ("QML file loaded successfully");

#if 0
  qmlRegisterSingletonType (
    QUrl (QStringLiteral ("qrc:/qt/qml/ZrythmStyle/Style.qml")),
    "ZrythmStyle", 1, 0, "Style");
  QQmlComponent component (
    impl_->qml_engine_, QUrl ("qrc:/qt/qml/ZrythmStyle/Style.qml"),
    QQmlComponent::PreferSynchronous);
  auto * obj = component.create ();
  auto palette = QQmlProperty::read (obj, "colorPalette").value<QPalette> ();
  // doesn't work as expected, accent color becomes green
  // setPalette (palette);
#endif
}

void
ZrythmApplication::onEngineOutput ()
{
  QByteArray output = impl_->engine_process_->readAllStandardOutput ();
  z_info (
    "\n[ === Engine output === ]\n{}\n[ === End engine output === ]",
    zrythm::utils::to_std_string (output));
}

void
ZrythmApplication::setup_ipc ()
{
  return; // skip for now
#if 0
  socket_ = new QLocalSocket (this);
  socket_->connectToServer (QString::fromUtf8 (IPC_SOCKET_NAME));
  if (socket_->waitForConnected (1000))
    {
      z_info ("Connected to IPC server");
    }
  else
    {
      z_error ("Failed to connect to IPC server: {}", socket_->errorString ());
    }
#endif
}

void
ZrythmApplication::launch_engine_process ()
{
  return; // skip for now

  impl_->engine_process_ = new QProcess (this);
  impl_->engine_process_->setProcessChannelMode (QProcess::MergedChannels);
  std::filesystem::path path;
  const auto            path_from_env =
    QProcessEnvironment::systemEnvironment ().value (u"ZRYTHM_ENGINE_PATH"_s);
  if (!path_from_env.isEmpty ())
    {
      path = utils::Utf8String::from_qstring (path_from_env).to_path ();
    }
  else
    {
      path =
        utils::Utf8String::from_qstring (applicationDirPath ()).to_path ()
        / "zrythm-engine";
    }
  z_info (
    "Starting engine process at {} (application file path: {})", path,
    applicationFilePath ());

  // Connect the readyReadStandardOutput signal to the new slot
  connect (
    impl_->engine_process_.get (), &QProcess::readyReadStandardOutput, this,
    &ZrythmApplication::onEngineOutput);

  impl_->engine_process_->start (
    utils::Utf8String::from_path (path).to_qstring ());
  if (impl_->engine_process_->waitForStarted ())
    {
      z_info (
        "Started engine process with PID: {}",
        impl_->engine_process_->processId ());
      z_info ("To debug, run: gdb -p {}", impl_->engine_process_->processId ());
    }
  else
    {
      z_warning (
        "Failed to start engine process: {}",
        impl_->engine_process_->errorString ());
    }
}

void
ZrythmApplication::onAboutToQuit ()
{
  z_info ("Shutting down...");
  // QML Canvas items give up their textures with deleteLater(), which Qt
  // processes during the exit cleanup of the main event loop. The engine
  // must therefore be destroyed before the loop ends.
  impl_->qml_engine_.reset ();
}

bool
ZrythmApplication::notify (QObject * receiver, QEvent * event)
{
  if (zrythm::utils::is_tracy_initialized ())
    {
      FrameMarkNamed ("Qt event loop");
    }
  return QApplication::notify (receiver, event);
}

ZrythmApplication::~ZrythmApplication ()
{
  zrythm::utils::stop_tracy ();

  impl_->device_manager_->closeAudioDevice ();

  // The QML engine is normally destroyed in onAboutToQuit(). This is the
  // fallback for paths that end without aboutToQuit. The QML objects bind
  // to project objects and are destroyed while the project objects still
  // exist.
  impl_->qml_engine_.reset ();

  // Release project resources (engine, tracks, etc.) before tearing down
  // infrastructure.
  impl_->project_manager_.reset ();

  if (impl_->socket_)
    {
      if (impl_->socket_->state () == QLocalSocket::ConnectedState)
        {
          impl_->socket_->disconnectFromServer ();
        }
      impl_->socket_->close ();
    }
  if (impl_->engine_process_)
    {
      impl_->engine_process_->terminate ();
      impl_->engine_process_->waitForFinished ();
      if (impl_->engine_process_->state () != QProcess::NotRunning)
        {
          impl_->engine_process_->kill ();
        }
    }
}

zrythm::utils::AppSettings *
ZrythmApplication::appSettings () const
{
  return &impl_->application_core_->app_settings ();
}

zrythm::frontends::gui::ProjectManager *
ZrythmApplication::projectManager () const
{
  return impl_->project_manager_.get ();
}

zrythm::bootstrap::PluginManager *
ZrythmApplication::pluginManager () const
{
  return &impl_->application_core_->plugin_manager ();
}

zrythm::frontends::gui::NotificationCenter *
ZrythmApplication::notificationCenter () const
{
  return impl_->notification_center_.get ();
}

zrythm::frontends::gui::ScriptRunner *
ZrythmApplication::scriptRunner () const
{
  return impl_->script_runner_.get ();
}

zrythm::frontends::gui::TranslationManager *
ZrythmApplication::translationManager () const
{
  return impl_->translation_manager_.get ();
}

zrythm::frontends::gui::backend::DeviceManager *
ZrythmApplication::deviceManager () const
{
  return impl_->device_manager_.get ();
}

zrythm::frontends::gui::FileSystemModel *
ZrythmApplication::fileSystemModel () const
{
  return impl_->file_system_model_.get ();
}

dsp::ControlRoom *
ZrythmApplication::controlRoom () const
{
  return &impl_->application_core_->control_room ();
}

bootstrap::AppScope &
ZrythmApplication::appScope () const
{
  return impl_->application_core_->app_scope ();
}

ChordPresetManager *
ZrythmApplication::chordPresetManager () const
{
  return impl_->chord_preset_manager_.get ();
}

DirectoryManager &
ZrythmApplication::get_directory_manager () const
{
  return impl_->application_core_->directory_manager ();
}

QQmlApplicationEngine *
ZrythmApplication::get_qml_engine () const
{
  return impl_->qml_engine_.get ();
}

std::shared_ptr<frontends::gui::backend::DeviceManager>
ZrythmApplication::get_device_manager () const
{
  return impl_->device_manager_;
}

dsp::IHardwareAudioInterface &
ZrythmApplication::hw_audio_interface () const
{
  return *impl_->hw_audio_interface_;
}

bool
ZrythmApplication::dummyEngine () const
{
  return impl_->request_.dummy_engine;
}
