// SPDX-FileCopyrightText: © 2018-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "zrythm-config.h"

#include <chrono>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <ranges>
#include <utility>

#include "utils/format_qt.h"
#include <fmt/std.h>

#include "dsp/dummy_hardware_audio_interface.h"
#include "dsp/juce_hardware_audio_interface.h"
#include "engine/session/midi_mapping.h"
#include "frontends/gui/backend/app_scope.h"
#include "frontends/gui/backend/offscreen_qml_scene.h"
#include "frontends/gui/backend/plugin_protocol_paths.h"
#include "frontends/gui/backend/script_runner.h"
#include "frontends/scripting/script_service.h"
#include "plugins/lv2_plugin_format.h"
#include "utils/backtrace.h"
#include "utils/directory_manager.h"
#include "utils/dsp_context.h"
#include "utils/exceptions.h"
#include "utils/format_juce.h"
#include "utils/qt.h"
#include "utils/thread_safe_fftw.h"
#include "utils/tracy.h"
#include "utils/utf8_string.h"
#include "utils/version.h"

#include <QEvent>
#include <QFile>
#include <QFileInfo>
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

#include <juce_audio_formats/juce_audio_formats.h>

// FIXME: temporarily disabled - engine-process not currently used
// #include "engine-process/ipc_message.h"
#include "frontends/gui/backend/juce_event_loop_bridge.h"

#include "zrythm_application.h"
#include <backward.hpp>

using namespace zrythm;
using namespace zrythm::frontends::gui;
using namespace Qt::StringLiterals;

namespace
{

/// Loads a metronome click sample embedded as a Qt resource.
juce::AudioSampleBuffer
load_metronome_sample (const QString &resource_path)
{
  QFile file (resource_path);
  if (!file.open (QFile::ReadOnly))
    {
      throw std::runtime_error (
        fmt::format ("Failed to open file at {}", file.fileName ()));
    }

  const QByteArray                         wav_bytes = file.readAll ();
  std::unique_ptr<juce::AudioFormatReader> reader;
  {
    auto stream = std::make_unique<juce::MemoryInputStream> (
      wav_bytes.constData (), static_cast<size_t> (wav_bytes.size ()), false);
    juce::WavAudioFormat wav_format;
    reader.reset (wav_format.createReaderFor (stream.release (), true));
  }
  if (reader == nullptr)
    {
      throw std::runtime_error (
        fmt::format ("Not a valid WAV: {}", resource_path));
    }

  const int num_channels = static_cast<int> (reader->numChannels);
  const int num_samples = static_cast<int> (reader->lengthInSamples);

  juce::AudioSampleBuffer buffer (num_channels, num_samples);
  reader->read (&buffer, 0, num_samples, 0, true, num_channels > 1);
  return buffer;
}

/**
 * @brief Delay between the end of startup and the quit of
 * --quit-after-startup.
 */
constexpr auto kQuitAfterStartupDelay = std::chrono::seconds{ 5 };

/**
 * @brief Time that --quit-after-startup gives startup to finish.
 *
 * The application quits with EXIT_FAILURE when startup is not finished
 * after this time.
 */
constexpr auto kStartupTimeLimit = std::chrono::seconds{ 60 };

/**
 * @brief Time between the quit request of a session operation and the
 * start of the quit. It leaves the caller time to send the reply of
 * the request that asked for the quit.
 */
constexpr auto kQuitRequestDelay = std::chrono::milliseconds{ 250 };

/**
 * @brief Longest time a quit waits for the project work in progress.
 * A quit that waits longer ends the application anyway.
 */
constexpr auto kQuitWaitLimit = std::chrono::seconds{ 30 };

} // namespace

class ZrythmApplication::Impl
{
public:
  std::unique_ptr<backward::SignalHandling> signal_handling_;
  std::unique_ptr<juce::ScopedJuceInitialiser_GUI>
    juce_message_handler_initializer_;

  utils::QObjectUniquePtr<utils::AppSettings> app_settings_;

  /** Directories of the settings, data and caches of this run. */
  utils::UserDirectories user_dirs_{};

  utils::QObjectUniquePtr<QLocalSocket> socket_;

  std::unique_ptr<DirectoryManager> dir_manager_;
  // members die in reverse declaration order, so the runner dies
  // before the center and the service it uses
  utils::QObjectUniquePtr<NotificationCenter>           notification_center_;
  std::unique_ptr<frontends::scripting::ScriptService>  script_service_;
  utils::QObjectUniquePtr<ScriptRunner>                 script_runner_;
  utils::QObjectUniquePtr<TranslationManager>           translation_manager_;
  utils::QObjectUniquePtr<ProjectManager>               project_manager_;
  utils::QObjectUniquePtr<FileSystemModel>              file_system_model_;
  std::unique_ptr<AppScope>                             app_scope_;
  utils::QObjectUniquePtr<engine::session::ControlRoom> control_room_;

  utils::QObjectUniquePtr<ChordPresetManager> chord_preset_manager_;

  utils::QObjectUniquePtr<zrythm::frontends::gui::old_dsp::plugins::PluginManager>
    plugin_manager_;

  utils::QObjectUniquePtr<QProcess> engine_process_;

  std::unique_ptr<frontends::gui::backend::JuceEventLoopBridge>
    juce_event_loop_bridge_;

  utils::QObjectUniquePtr<QQmlApplicationEngine> qml_engine_;

  utils::QObjectUniquePtr<QTranslator> translator_;

  std::shared_ptr<frontends::gui::backend::DeviceManager> device_manager_;

  std::unique_ptr<dsp::IHardwareAudioInterface> hw_audio_interface_;

  std::unique_ptr<engine::session::MidiMappings> midi_mappings_;

  /** DSP context (disables denormals) for the main thread. */
  std::unique_ptr<DspContextRAII> dsp_context_;

  /** Whether the command line requested a project to open or to create. */
  bool startup_project_requested_{};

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
   * out, or the script requested with --script did not run to its end.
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
   * project work in progress. Null until a quit is requested.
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
  if (const auto verification = verify_installation (); !verification)
    {
      throw utils::ZrythmException (verification.error ().view ());
    }

  // install signal handlers
  impl_->signal_handling_ = utils::Backtrace::init_signal_handlers ();

  /* app info */
  setApplicationName (u"Zrythm"_s);
  setApplicationVersion (QString::fromUtf8 (PACKAGE_VERSION));
  setOrganizationName (u"Zrythm.org"_s);
  setOrganizationDomain (u"zrythm.org"_s);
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

  // # https://github.com/FFTW/fftw3/issues/16
  ThreadSafeFFTW ();

  // Register meta-types
  qRegisterMetaType<utils::ExpandableTickRange> ();

  // Parsed before anything below is created: --help, --version and an
  // invalid command line exit here, and the user directories decide
  // where the settings and the log are written
  setup_command_line_options ();
  cmd_line_parser_.process (*this);
  validate_command_line ();
  setup_user_directories ();

  impl_->app_settings_ = utils::make_qobject_unique<utils::AppSettings> (
    impl_->user_dirs_.make_settings_backend (), impl_->user_dirs_, this);
  auto * app_settings = impl_->app_settings_.get ();
  impl_->dir_manager_ = std::make_unique<DirectoryManager> (
    [app_settings] () {
      return utils::Utf8String::from_qstring (app_settings->zrythmUserPath ())
        .to_path ();
    },
    [app_settings] () {
      return utils::Utf8String::
        from_qstring (app_settings->zrythmUserPathDefaultValue ())
          .to_path ();
    },
    [] () {
      return utils::Utf8String::from_qstring (applicationDirPath ()).to_path ();
    });
  utils::init_logging (impl_->user_dirs_);
  if (impl_->user_dirs_.is_private ())
    {
      z_info (
        "Data directory: '{}'; cache directory: '{}'",
        impl_->user_dirs_.data_dir (), impl_->user_dirs_.cache_dir ());
    }
  process_command_line ();

  zrythm::utils::start_tracy ();
  zrythm::utils::set_thread_name ("Main");

  ZoneScopedN ("App initialization");

  // Application-scope state; control room objects register into its
  // registry
  impl_->app_scope_ = std::make_unique<AppScope> ();

  // Create control room after command-line parsing to avoid leaking
  // AudioBuffers when --help/--version calls std::exit()
  impl_
    ->control_room_ = utils::make_qobject_unique<engine::session::ControlRoom> (
    impl_->app_scope_->registry (),
    load_metronome_sample (u":/qt/qml/Zrythm/wav/square_emphasis.wav"_s),
    load_metronome_sample (u":/qt/qml/Zrythm/wav/square_normal.wav"_s),
    [this] () -> engine::session::ControlRoom::RealtimeTracks {
      if (!impl_->project_manager_)
        {
          return {};
        }
      auto * project_session = impl_->project_manager_->activeSession ();
      if (project_session == nullptr)
        {
          return {};
        }
      return project_session->project ()->tracks_rt_;
    },
    this);

  impl_->chord_preset_manager_ =
    utils::make_qobject_unique<ChordPresetManager> (this);

  // Initialize JUCE
  impl_->juce_message_handler_initializer_ =
    std::make_unique<juce::ScopedJuceInitialiser_GUI> ();

  // Dispatch JUCE events (JUCE messages and X11 events for JUCE-created
  // windows) inside Qt's event loop (no-op outside GNU/Linux)
  impl_->juce_event_loop_bridge_ =
    std::make_unique<frontends::gui::backend::JuceEventLoopBridge> ();

  impl_->notification_center_ =
    utils::make_qobject_unique<NotificationCenter> (this);
  impl_->script_service_ =
    std::make_unique<frontends::scripting::ScriptService> ();
  impl_->script_runner_ = utils::make_qobject_unique<ScriptRunner> (
    *impl_->script_service_, *impl_->notification_center_, this);
  impl_->project_manager_ =
    utils::make_qobject_unique<ProjectManager> (*impl_->app_settings_, this);
  if (cmd_line_parser_.isSet (u"script"_s))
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
  QObject::connect (
    this, &QCoreApplication::aboutToQuit, this,
    &ZrythmApplication::onAboutToQuit);
  if (cmd_line_parser_.isSet (u"quit-after-startup"_s))
    {
      setup_quit_after_startup ();
    }
  impl_->translation_manager_ = utils::make_qobject_unique<TranslationManager> (
    *impl_->app_settings_, this);
  impl_->file_system_model_ = utils::make_qobject_unique<FileSystemModel> (this);
  impl_->plugin_manager_ = utils::make_qobject_unique<
    zrythm::frontends::gui::old_dsp::plugins::PluginManager> (
    [this] (const auto protocol) {
      return plugins::PluginProtocolPaths (*impl_->app_settings_)
        .get_for_protocol (protocol);
    },
    impl_->user_dirs_, this);

  launch_engine_process ();

  // disable denormals on the main thread
  impl_->dsp_context_ = std::make_unique<DspContextRAII> ();

  setup_device_manager ();

  setup_control_room ();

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
  if (impl_->quit_timer_ && !impl_->startup_project_requested_)
    {
      startupFinished ();
    }
}

void
ZrythmApplication::setup_quit_after_startup ()
{
  z_info (
    "Quitting {} seconds after startup; a project was requested: {}",
    kQuitAfterStartupDelay.count (), impl_->startup_project_requested_);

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
  impl_->startup_limit_timer_->start (kStartupTimeLimit);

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
  impl_->quit_timer_->start (kQuitAfterStartupDelay);
}

void
ZrythmApplication::startupTimeLimitReached ()
{
  z_warning (
    "Startup did not finish within {} seconds", kStartupTimeLimit.count ());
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
        "Project work did not end within {} seconds; quitting anyway",
        kQuitWaitLimit.count ());
      finish_quit ();
    });
  impl_->quit_wait_timer_->start (kQuitWaitLimit);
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

void
ZrythmApplication::setup_control_room ()
{
  {
    auto * control_room = impl_->control_room_.get ();
    auto * app_settings = impl_->app_settings_.get ();
    control_room->setDimOutput (app_settings->monitorDimEnabled ());
    QObject::connect (
      control_room, &engine::session::ControlRoom::dimOutputChanged,
      app_settings, &utils::AppSettings::set_monitorDimEnabled);

    control_room->muteVolume ()->setBaseValue (
      control_room->muteVolume ()->range ().convertTo0To1 (
        app_settings->monitorMuteVolume ()));
    QObject::connect (
      control_room->muteVolume (), &dsp::ProcessorParameter::baseValueChanged,
      app_settings, [app_settings, control_room] (float value) {
        app_settings->set_monitorMuteVolume (
          control_room->muteVolume ()->range ().convertFrom0To1 (value));
      });

    control_room->listenVolume ()->setBaseValue (
      control_room->listenVolume ()->range ().convertTo0To1 (
        app_settings->monitorListenVolume ()));
    QObject::connect (
      control_room->listenVolume (), &dsp::ProcessorParameter::baseValueChanged,
      app_settings, [app_settings, control_room] (float value) {
        app_settings->set_monitorListenVolume (
          control_room->listenVolume ()->range ().convertFrom0To1 (value));
      });

    control_room->dimVolume ()->setBaseValue (
      control_room->dimVolume ()->range ().convertTo0To1 (
        app_settings->monitorDimVolume ()));
    QObject::connect (
      control_room->dimVolume (), &dsp::ProcessorParameter::baseValueChanged,
      app_settings, [app_settings, control_room] (float value) {
        app_settings->set_monitorDimVolume (
          control_room->dimVolume ()->range ().convertFrom0To1 (value));
      });

    {
      auto * monitor_fader = control_room->monitorFader ();
      monitor_fader->gain ()->setBaseValue (
        monitor_fader->gain ()->range ().convertTo0To1 (
          app_settings->monitorVolume ()));
      QObject::connect (
        monitor_fader->gain (), &dsp::ProcessorParameter::baseValueChanged,
        app_settings, [app_settings, monitor_fader] (float value) {
          app_settings->set_monitorVolume (
            monitor_fader->gain ()->range ().convertFrom0To1 (value));
        });

      monitor_fader->monoToggle ()->setBaseValue (
        app_settings->monitorMonoEnabled () ? 1.f : 0.f);
      QObject::connect (
        monitor_fader->monoToggle (), &dsp::ProcessorParameter::baseValueChanged,
        app_settings, [app_settings, monitor_fader] (float value) {
          app_settings->set_monitorMonoEnabled (
            monitor_fader->monoToggle ()->range ().isToggled (value));
        });

      monitor_fader->mute ()->setBaseValue (
        app_settings->monitorMuteEnabled () ? 1.f : 0.f);
      QObject::connect (
        monitor_fader->mute (), &dsp::ProcessorParameter::baseValueChanged,
        app_settings, [app_settings, monitor_fader] (float value) {
          app_settings->set_monitorMuteEnabled (
            monitor_fader->mute ()->range ().isToggled (value));
        });
    }

    {
      auto * metronome = control_room->metronome ();
      metronome->setVolume (
        static_cast<float> (app_settings->metronomeVolume ()));
      QObject::connect (
        metronome, &dsp::Metronome::volumeChanged, app_settings,
        [app_settings] (float value) {
          app_settings->set_metronomeVolume (static_cast<double> (value));
        });
      QObject::connect (
        app_settings, &utils::AppSettings::metronomeVolumeChanged, metronome,
        [metronome] (double value) {
          metronome->setVolume (static_cast<float> (value));
        });

      metronome->setEnabled (app_settings->metronomeEnabled ());
      QObject::connect (
        metronome, &dsp::Metronome::enabledChanged, app_settings,
        &utils::AppSettings::set_metronomeEnabled);
      QObject::connect (
        app_settings, &utils::AppSettings::metronomeEnabledChanged, metronome,
        &dsp::Metronome::setEnabled);
    }
  }
}

void
ZrythmApplication::setup_device_manager ()
{
  const bool dummy_engine = dummyEngine ();
  const auto filepath =
    utils::Utf8String::from_path (
      impl_->user_dirs_.data_dir () / u8"device_setup.xml")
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

std::expected<void, zrythm::utils::Utf8String>
ZrythmApplication::verify_installation ()
{
  // the LV2 world created during startup requires the LV2 specification
  // bundles
  const auto spec_bundles_dir =
    zrythm::plugins::Lv2PluginFormat::get_spec_bundles_dir ();
  std::error_code ec;
  if (!std::filesystem::is_directory (spec_bundles_dir, ec))
    {
      return std::unexpected (
        zrythm::utils::Utf8String::from_utf8_encoded_string (
          fmt::format (
            "LV2 specification bundles not found in '{}': the installation is "
            "incomplete (reinstall Zrythm)",
            spec_bundles_dir)));
    }

  const auto num_bundles = std::ranges::count_if (
    std::filesystem::directory_iterator{ spec_bundles_dir, ec },
    [] (const auto &entry) {
      return entry.is_directory () && entry.path ().extension () == ".lv2";
    });
  if (ec || num_bundles == 0)
    {
      return std::unexpected (
        zrythm::utils::Utf8String::from_utf8_encoded_string (
          fmt::format (
            "no LV2 specification bundles (.lv2 directories) found in '{}'",
            spec_bundles_dir)));
    }

  return {};
}

void
ZrythmApplication::setup_command_line_options ()
{
  cmd_line_parser_.setApplicationDescription (
    u"Zrythm Digital Audio Workstation"_s);
  cmd_line_parser_.addHelpOption ();
  cmd_line_parser_.addVersionOption ();

  cmd_line_parser_.addOptions (
    {
      { u"project"_s, tr ("Open project"), u"project"_s, u"project"_s },
      {
       u"new-project"_s, tr ("Create a new project in the given directory, then open it"),
       u"directory"_s, },
      { u"new-project-with-template"_s,
       tr (
          "Create the new project from the project in the given directory, "
          "together with --new-project"),
       u"directory"_s },
      { u"script"_s,
       tr (
          "Run the JavaScript file against the project once the project is "
          "loaded, together with --new-project, --project or a project "
          "argument. With --quit-after-startup, the application exits with "
          "status 1 when the script fails, is stopped or cannot be read"),
       u"file"_s },
      { u"user-data-dir"_s,
       tr (
          "Keep settings, data and caches in the given directory instead "
          "of the system locations"),
       u"directory"_s },
      {
       u"dummy"_s, tr ("Use dummy audio/midi engine"),
       },
      {
       u"quit-after-startup"_s, tr (
          "Exit %1 seconds after startup. Exit with status 1 when the "
          "project could not be loaded or created, when startup is not "
          "finished after %2 seconds, or when the script given with "
          "--script did not run to its end")
          .arg (static_cast<int> (kQuitAfterStartupDelay.count ()))
          .arg (static_cast<int> (kStartupTimeLimit.count ())),
       },
  });

  cmd_line_parser_.addPositionalArgument (
    u"project"_s, tr ("Project file (.zpj) or project directory to open"),
    u"[project]"_s);
}

void
ZrythmApplication::validate_command_line () const
{
  const auto exit_with_error = [] (const QString &message) {
    QCommandLineParser::showMessageAndExit (
      QCommandLineParser::MessageType::Error,
      applicationName () + ": " + message + '\n', EXIT_FAILURE);
  };

  const auto scripts = cmd_line_parser_.values (u"script"_s);
  if (scripts.size () > 1)
    {
      exit_with_error (tr ("Give --script only once."));
    }
  if (!scripts.isEmpty () && scripts.front ().trimmed ().isEmpty ())
    {
      exit_with_error (tr ("Option --script needs a file."));
    }
  if (!scripts.isEmpty () && !project_requested_on_command_line ())
    {
      exit_with_error (
        tr ("Option --script needs --new-project, --project or a project."));
    }

  const auto projects = cmd_line_parser_.values (u"project"_s);
  if (!projects.isEmpty () && projects.front ().trimmed ().isEmpty ())
    {
      exit_with_error (tr ("Option --project needs a project."));
    }
  const auto project_arguments = cmd_line_parser_.positionalArguments ();
  if (
    !project_arguments.isEmpty ()
    && project_arguments.front ().trimmed ().isEmpty ())
    {
      exit_with_error (tr ("A project argument cannot be empty."));
    }

  const auto new_project_dirs = cmd_line_parser_.values (u"new-project"_s);
  if (new_project_dirs.size () > 1)
    {
      exit_with_error (tr ("Give --new-project only once."));
    }
  const auto template_dirs =
    cmd_line_parser_.values (u"new-project-with-template"_s);
  if (template_dirs.size () > 1)
    {
      exit_with_error (tr ("Give --new-project-with-template only once."));
    }
  if (new_project_dirs.isEmpty ())
    {
      if (!template_dirs.isEmpty ())
        {
          exit_with_error (
            tr ("Option --new-project-with-template needs --new-project."));
        }
      return;
    }
  if (new_project_dirs.front ().trimmed ().isEmpty ())
    {
      exit_with_error (tr ("Option --new-project needs a directory."));
    }
  if (cmd_line_parser_.isSet (u"project"_s))
    {
      exit_with_error (
        tr ("Options --project and --new-project cannot be used together."));
    }
  if (!cmd_line_parser_.positionalArguments ().isEmpty ())
    {
      exit_with_error (
        tr ("A project argument cannot be used together with --new-project."));
    }
  if (!template_dirs.isEmpty () && template_dirs.front ().trimmed ().isEmpty ())
    {
      exit_with_error (
        tr ("Option --new-project-with-template needs a directory."));
    }
}

void
ZrythmApplication::setup_user_directories ()
{
  if (!cmd_line_parser_.isSet (u"user-data-dir"_s))
    {
      return;
    }

  const auto directory =
    utils::Utf8String::from_qstring (
      cmd_line_parser_.value (u"user-data-dir"_s).trimmed ())
      .to_path ();
  auto user_dirs = utils::UserDirectories::make_private (directory);
  if (!user_dirs)
    {
      throw utils::ZrythmException (user_dirs.error ().view ());
    }
  impl_->user_dirs_ = std::move (*user_dirs);

  // Every location is requested here, so a location that cannot be given
  // ends the startup before a binding reads it
  impl_->user_dirs_.check_locations ();
}

void
ZrythmApplication::process_command_line ()
{
  // validate_command_line() admits at most one project request
  if (cmd_line_parser_.isSet (u"new-project"_s))
    {
      // A relative directory is taken from the working directory
      impl_->new_project_parent_dir_ =
        QFileInfo (cmd_line_parser_.value (u"new-project"_s).trimmed ())
          .absoluteFilePath ();
      if (cmd_line_parser_.isSet (u"new-project-with-template"_s))
        {
          impl_->new_project_template_dir_ =
            QFileInfo (
              cmd_line_parser_.value (u"new-project-with-template"_s).trimmed ())
              .absoluteFilePath ();
        }
    }
  else if (cmd_line_parser_.isSet (u"project"_s))
    {
      setPendingProjectFile (cmd_line_parser_.value (u"project"_s));
    }
  else if (!cmd_line_parser_.positionalArguments ().isEmpty ())
    {
      setPendingProjectFile (cmd_line_parser_.positionalArguments ().front ());
    }
  impl_->startup_project_requested_ =
    !pending_project_file_.isEmpty ()
    || !impl_->new_project_parent_dir_.isEmpty ();

  // A relative file is taken from the working directory
  if (cmd_line_parser_.isSet (u"script"_s))
    {
      impl_->script_file_ =
        QFileInfo (cmd_line_parser_.value (u"script"_s).trimmed ())
          .absoluteFilePath ();
    }
}

bool
ZrythmApplication::project_requested_on_command_line () const
{
  return cmd_line_parser_.isSet (u"new-project"_s)
         || cmd_line_parser_.isSet (u"project"_s)
         || !cmd_line_parser_.positionalArguments ().isEmpty ();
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
  const auto result = impl_->script_runner_->runFile (
    *session.operationDispatcher (), script_file);
  if (result.outcome != frontends::scripting::ScriptOutcome::Completed)
    {
      impl_->exit_status_ = EXIT_FAILURE;
    }
}

void
ZrythmApplication::setPendingProjectFile (const QString &path)
{
  if (path.isEmpty ())
    return;

  // ProjectManager::loadProject() expects a project directory, so resolve
  // .zpj files to their parent directory
  const QFileInfo file_info (path);
  const auto      dir_path =
    file_info.isDir ()
      ? file_info.absoluteFilePath ()
      : file_info.absoluteDir ().absolutePath ();

  if (dir_path == pending_project_file_)
    return;

  z_info ("Project to open: {}", dir_path);
  pending_project_file_ = dir_path;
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
  return impl_->startup_project_requested_;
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

  // The QML objects bind to project objects. They are destroyed while the
  // project objects still exist.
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
  return impl_->app_settings_.get ();
}

zrythm::frontends::gui::ProjectManager *
ZrythmApplication::projectManager () const
{
  return impl_->project_manager_.get ();
}

zrythm::frontends::gui::old_dsp::plugins::PluginManager *
ZrythmApplication::pluginManager () const
{
  return impl_->plugin_manager_.get ();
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

engine::session::ControlRoom *
ZrythmApplication::controlRoom () const
{
  return impl_->control_room_.get ();
}

AppScope &
ZrythmApplication::appScope () const
{
  return *impl_->app_scope_;
}

ChordPresetManager *
ZrythmApplication::chordPresetManager () const
{
  return impl_->chord_preset_manager_.get ();
}

DirectoryManager &
ZrythmApplication::get_directory_manager () const
{
  return *impl_->dir_manager_;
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
  return cmd_line_parser_.isSet (u"dummy"_s);
}
