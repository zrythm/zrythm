// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <stdexcept>
#include <utility>

#include "utils/format_qt.h"
#include <fmt/std.h>

#include "bootstrap/app_scope.h"
#include "bootstrap/application_core.h"
#include "bootstrap/juce_event_loop_bridge.h"
#include "bootstrap/plugin_manager.h"
#include "bootstrap/plugin_protocol_paths.h"
#include "bootstrap/verify_installation.h"
#include "dsp/metronome.h"
#include "dsp/parameter.h"
#include "frontends/scripting/script_service.h"
#include "utils/app_settings.h"
#include "utils/directory_manager.h"
#include "utils/exceptions.h"
#include "utils/expandable_tick_range.h"
#include "utils/logger.h"
#include "utils/qt.h"
#include "utils/thread_safe_fftw.h"
#include "utils/user_directories.h"
#include "utils/utf8_string.h"

#include <QCoreApplication>
#include <QFile>

#include <fmt/format.h>
#include <juce_audio_formats/juce_audio_formats.h>

using namespace Qt::StringLiterals;

namespace zrythm::bootstrap
{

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

} // namespace

class ApplicationCore::Impl
{
public:
  /** Starts the JUCE message thread, which runs until this member dies. */
  std::unique_ptr<juce::ScopedJuceInitialiser_GUI>
    juce_message_handler_initializer_;

  /**
   * Dispatches the JUCE events inside the event loop of the host. It
   * dies before the JUCE message thread, as the bridge requires.
   */
  std::unique_ptr<JuceEventLoopBridge> juce_event_loop_bridge_;

  /** Directories of the settings, data and caches of this run. */
  utils::UserDirectories user_dirs_;

  utils::QObjectUniquePtr<utils::AppSettings> app_settings_;

  std::unique_ptr<DirectoryManager>            dir_manager_;
  std::unique_ptr<AppScope>                    app_scope_;
  utils::QObjectUniquePtr<engine::ControlRoom> control_room_;

  std::unique_ptr<frontends::scripting::ScriptService> script_service_;

  utils::QObjectUniquePtr<PluginManager> plugin_manager_;
};

ApplicationCore::ApplicationCore (
  const command_line::Request                &request,
  engine::ControlRoom::RealtimeFadersProvider rt_faders_provider,
  QObject *                                   parent)
    : QObject (parent), impl_ (std::make_unique<Impl> ())
{
  if (const auto verification = verify_installation (); !verification)
    {
      throw utils::ZrythmException (verification.error ().view ());
    }

  // Makes the FFTW planner thread safe (https://github.com/FFTW/fftw3/issues/16)
  ThreadSafeFFTW ();

  // Lets queued connections carry an ExpandableTickRange
  qRegisterMetaType<utils::ExpandableTickRange> ();

  if (request.user_data_dir)
    {
      auto user_dirs =
        utils::UserDirectories::make_private (*request.user_data_dir);
      if (!user_dirs)
        {
          throw utils::ZrythmException (user_dirs.error ().view ());
        }
      impl_->user_dirs_ = std::move (*user_dirs);

      // Every location is requested here, so a location that cannot be
      // given ends the startup before anything reads it
      impl_->user_dirs_.check_locations ();
    }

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
      return utils::Utf8String::
        from_qstring (QCoreApplication::applicationDirPath ())
          .to_path ();
    });
  utils::init_logging (impl_->user_dirs_);
  if (impl_->user_dirs_.is_private ())
    {
      z_info (
        "Data directory: '{}'; cache directory: '{}'",
        impl_->user_dirs_.data_dir (), impl_->user_dirs_.cache_dir ());
    }

  impl_->app_scope_ = std::make_unique<AppScope> ();
  impl_->control_room_ = utils::make_qobject_unique<engine::ControlRoom> (
    impl_->app_scope_->registry (),
    load_metronome_sample (u":/bootstrap/square_emphasis.wav"_s),
    load_metronome_sample (u":/bootstrap/square_normal.wav"_s),
    std::move (rt_faders_provider), this);
  connect_control_room_to_settings ();

  // Initialize JUCE
  impl_->juce_message_handler_initializer_ =
    std::make_unique<juce::ScopedJuceInitialiser_GUI> ();
  impl_->juce_event_loop_bridge_ = std::make_unique<JuceEventLoopBridge> ();

  impl_->script_service_ =
    std::make_unique<frontends::scripting::ScriptService> ();

  impl_->plugin_manager_ = utils::make_qobject_unique<PluginManager> (
    [this] (const auto protocol) {
      PluginProtocolPaths paths (*impl_->app_settings_, *impl_->dir_manager_);
      return paths.get_for_protocol (protocol);
    },
    impl_->user_dirs_, *impl_->dir_manager_, this);
}

ApplicationCore::~ApplicationCore () = default;

void
ApplicationCore::connect_control_room_to_settings ()
{
  auto * control_room = impl_->control_room_.get ();
  auto * app_settings = impl_->app_settings_.get ();
  control_room->setDimOutput (app_settings->monitorDimEnabled ());
  QObject::connect (
    control_room, &engine::ControlRoom::dimOutputChanged, app_settings,
    &utils::AppSettings::set_monitorDimEnabled);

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
    metronome->setVolume (static_cast<float> (app_settings->metronomeVolume ()));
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

const utils::UserDirectories &
ApplicationCore::user_directories () const
{
  return impl_->user_dirs_;
}

utils::AppSettings &
ApplicationCore::app_settings () const
{
  return *impl_->app_settings_;
}

DirectoryManager &
ApplicationCore::directory_manager () const
{
  return *impl_->dir_manager_;
}

AppScope &
ApplicationCore::app_scope () const
{
  return *impl_->app_scope_;
}

engine::ControlRoom &
ApplicationCore::control_room () const
{
  return *impl_->control_room_;
}

PluginManager &
ApplicationCore::plugin_manager () const
{
  return *impl_->plugin_manager_;
}

frontends::scripting::ScriptService &
ApplicationCore::script_service () const
{
  return *impl_->script_service_;
}

} // namespace zrythm::bootstrap
