// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "dsp/dummy_hardware_audio_interface.h"
#include "plugins/plugin_catalog.h"
#include "structure/project/project.h"
#include "utils/app_settings.h"
#include "utils/io_utils.h"
#include "utils/registry_utils.h"
#include "utils/typed_uuid_reference.h"

#include "helpers/in_memory_settings_backend.h"
#include "helpers/mock_hardware_midi_interface.h"
#include "helpers/scoped_juce_qapplication.h"

#include <gtest/gtest.h>
#include <juce_audio_processors/juce_audio_processors.h>

namespace zrythm::test_helpers
{

/**
 * @brief The objects a minimal project needs, and a factory that makes
 * the project.
 *
 * The constructor makes a temporary directory, a dummy audio interface,
 * a mock MIDI interface, settings over an in-memory backend, a registry
 * that holds the control-room fader and the metronome, and a plugin
 * catalog that starts empty. create_minimal_project() makes a project
 * over them. Every object lives until the environment is destroyed, so
 * a project must not outlive it.
 */
class ProjectEnvironment
{
public:
  ProjectEnvironment ()
      : registry_ (std::make_unique<utils::ObjectRegistry> (nullptr)),
        monitor_fader_ (
          utils::create_object<dsp::Fader> (
            *registry_,
            *registry_,
            dsp::PortType::Audio,
            u8"Test Control Room",
            dsp::Fader::Options{ .hard_limit_output = true })),
        metronome_ (
          utils::create_object<dsp::Metronome> (
            *registry_,
            *registry_,
            juce::AudioSampleBuffer (2, 512),
            juce::AudioSampleBuffer (2, 512),
            true,
            1.0f))
  {
    temp_dir_obj_ = utils::io::make_tmp_dir ();
    project_dir_ =
      utils::Utf8String::from_qstring (temp_dir_obj_->path ()).to_path ();

    hw_interface_ = std::make_unique<dsp::DummyHardwareAudioInterface> ();

    plugin_format_manager_ = std::make_shared<juce::AudioPluginFormatManager> ();
    juce::addDefaultFormatsToManager (*plugin_format_manager_);

    auto settings_backend = std::make_unique<InMemorySettingsBackend> ();
    app_settings_ = std::make_unique<utils::AppSettings> (
      std::move (settings_backend), utils::UserDirectories{});

    plugin_catalog_ =
      utils::make_qobject_unique<plugins::discovery::PluginCatalog> ();
  }

  ProjectEnvironment (const ProjectEnvironment &) = delete;
  ProjectEnvironment &operator= (const ProjectEnvironment &) = delete;
  ProjectEnvironment (ProjectEnvironment &&) = delete;
  ProjectEnvironment &operator= (ProjectEnvironment &&) = delete;
  ~ProjectEnvironment () = default;

  /**
   * @brief Recording callback that does nothing (the default).
   */
  static structure::tracks::TrackRecordingCallback
  make_null_recording_callback ()
  {
    return
      [] (
        const structure::tracks::Track::Uuid &, units::sample_t,
        const dsp::ITransport &, const dsp::MidiEventBuffer *,
        std::optional<structure::tracks::TrackProcessor::ConstStereoPortPair>,
        units::sample_u32_t) { };
  }

  /**
   * @brief Window factory that creates no windows (the default).
   */
  static plugins::PluginHostWindowFactory make_null_window_factory ()
  {
    return [] (plugins::Plugin &) -> std::unique_ptr<plugins::PluginHostWindow> {
      return nullptr;
    };
  }

  /**
   * Creates a minimal project.
   *
   * @param recording_callback Receives the recorded audio and MIDI of
   * the tracks.
   * @param window_factory Creates the windows of the plugins.
   * @param install_recording_callback Pass false when the project will
   * be handed to a ProjectSession: the session installs its own
   * recording callback, and Project refuses a second installation.
   */
  std::unique_ptr<structure::project::Project> create_minimal_project (
    structure::tracks::TrackRecordingCallback recording_callback =
      make_null_recording_callback (),
    plugins::PluginHostWindowFactory window_factory = make_null_window_factory (),
    bool install_recording_callback = true)
  {
    using namespace zrythm::structure::project;
    using namespace zrythm::plugins;

    Project::ProjectDirectoryPathProvider path_provider = [this] () {
      return project_dir_;
    };

    auto project = std::make_unique<Project> (
      *app_settings_, path_provider, *hw_interface_, midi_interface_,
      plugin_format_manager_, std::move (window_factory), *metronome_,
      *monitor_fader_, *plugin_catalog_);
    if (install_recording_callback)
      {
        project->install_recording_callback (std::move (recording_callback));
      }
    return project;
  }

  /**
   * @brief Overload that only customizes the window factory.
   */
  std::unique_ptr<structure::project::Project>
  create_minimal_project (plugins::PluginHostWindowFactory window_factory)
  {
    return create_minimal_project (
      make_null_recording_callback (), std::move (window_factory));
  }

  /**
   * @brief Creates a minimal project with no recording callback
   * installed; the project's owner must install its own before creating
   * tracks.
   */
  std::unique_ptr<structure::project::Project>
  create_minimal_project_without_recording_callback ()
  {
    return create_minimal_project (
      make_null_recording_callback (), make_null_window_factory (), false);
  }

  /** The settings of the application. */
  [[nodiscard]] utils::AppSettings &app_settings () const
  {
    return *app_settings_;
  }

  /** The plugin catalog, which starts empty. */
  [[nodiscard]] plugins::discovery::PluginCatalog &plugin_catalog () const
  {
    return *plugin_catalog_;
  }

protected:
  std::unique_ptr<QTemporaryDir>                    temp_dir_obj_;
  std::filesystem::path                             project_dir_;
  std::unique_ptr<dsp::DummyHardwareAudioInterface> hw_interface_;
  test_helpers::MockHardwareMidiInterface           midi_interface_;
  std::shared_ptr<juce::AudioPluginFormatManager>   plugin_format_manager_;
  std::unique_ptr<utils::AppSettings>               app_settings_;
  std::unique_ptr<utils::ObjectRegistry>            registry_;
  utils::TypedUuidReference<dsp::Fader>             monitor_fader_;
  utils::TypedUuidReference<dsp::Metronome>         metronome_;
  utils::QObjectUniquePtr<plugins::discovery::PluginCatalog> plugin_catalog_;
};

/**
 * @brief Shared test fixture: a minimal project environment (see
 * ProjectEnvironment) under a Qt application that also runs the JUCE
 * message loop.
 *
 * The environment is ready before SetUp() runs. Its objects are
 * protected members of the fixture, for the tests.
 */
class ProjectTestFixture
    : public ::testing::Test,
      protected ScopedJuceQApplication,
      protected ProjectEnvironment
{
protected:
  /**
   * @brief Starts nothing: the environment is ready when the fixture
   * is constructed. A test that overrides SetUp() may still call it
   * first.
   */
  void SetUp () override { }

  /**
   * @brief Frees nothing: the members free themselves in the correct
   * order (derived class destructor runs first, freeing the project
   * that references these objects, then base destructor frees them).
   */
  void TearDown () override { }
};

} // namespace zrythm::test_helpers
