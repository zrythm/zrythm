// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cassert>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "plugins/plugin.h"
#include "plugins/plugin_catalog.h"
#include "plugins/plugin_descriptor.h"
#include "plugins/plugin_factory.h"
#include "plugins/plugin_protocol.h"
#include "utils/main_thread_dispatcher.h"
#include "utils/object_registry.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace zrythm::test_helpers
{

/**
 * @brief A plugin factory whose JUCE plugin instantiations wait for the
 * test to end them.
 *
 * A plugin that a JUCE format hosts, such as a LADSPA plugin, is
 * created through the factory like in the application. The creation
 * stays pending until finish_next() or fail_next() answers it.
 */
class TestPluginFactory : public plugins::PluginFactory
{
public:
  /**
   * @brief Creates a factory over @p registry and @p catalog whose
   * pending creations the test ends.
   *
   * @param registry The registry the factory registers plugins with.
   * @param catalog The catalog the factory resolves descriptors with
   * and that add_ladspa_plugin() adds to.
   * @param main_thread_dispatcher Dispatches work to the main thread.
   * @param window_factory Makes the windows that host plugin editors.
   */
  TestPluginFactory (
    utils::IObjectRegistry             &registry,
    plugins::discovery::PluginCatalog  &catalog,
    utils::MainThreadClosureDispatcher &main_thread_dispatcher,
    plugins::PluginHostWindowFactory    window_factory);

  /**
   * @brief Adds a LADSPA plugin named @p name to the catalog of the
   * factory and returns its descriptor.
   *
   * The plugin is installed in the file that carries its name under
   * /plugins/, and its identifier is 9123.
   */
  const plugins::PluginDescriptor &add_ladspa_plugin (std::string_view name);

  /** The number of pending instantiations. */
  [[nodiscard]] std::size_t pending_count () const
  {
    return callbacks_.size ();
  }

  /**
   * @brief Ends the oldest pending instantiation with a plugin
   * instance, the way a format that loaded the plugin ends it.
   */
  void finish_next ();

  /**
   * @brief Ends the oldest pending instantiation with @p error, the
   * way a format that could not load the plugin ends it.
   */
  void fail_next (const juce::String &error);

private:
  /**
   * @brief A plugin instance as a JUCE format hands it over: a stereo
   * effect that takes and produces MIDI and has no parameters.
   */
  class FakeInstance : public juce::AudioPluginInstance
  {
  public:
    FakeInstance ()
    {
      juce::AudioProcessor::BusesLayout layout;
      layout.inputBuses.add (juce::AudioChannelSet::stereo ());
      layout.outputBuses.add (juce::AudioChannelSet::stereo ());
      setBusesLayout (layout);
    }

    const juce::String getName () const override { return "Test Plugin"; }
    void
    fillInPluginDescription (juce::PluginDescription &description) const override
    {
      description.name = getName ();
      description.category = "Effect";
    }
    void prepareToPlay (double, int) override { }
    void releaseResources () override { }
    void processBlock (juce::AudioBuffer<float> &, juce::MidiBuffer &) override
    {
    }
    double getTailLengthSeconds () const override { return 0.0; }
    bool   acceptsMidi () const override { return true; }
    bool   producesMidi () const override { return true; }
    juce::AudioProcessorEditor * createEditor () override { return nullptr; }
    bool                         hasEditor () const override { return false; }
    int                          getNumPrograms () override { return 1; }
    int                          getCurrentProgram () override { return 0; }
    void                         setCurrentProgram (int) override { }
    const juce::String           getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String &) override { }
    void getStateInformation (juce::MemoryBlock &dest_data) override
    {
      dest_data.setSize (0);
    }
    void setStateInformation (const void *, int) override { }
  };

  plugins::discovery::PluginCatalog                           &catalog_;
  std::vector<juce::AudioPluginFormat::PluginCreationCallback> callbacks_;
};

inline TestPluginFactory::TestPluginFactory (
  utils::IObjectRegistry             &registry,
  plugins::discovery::PluginCatalog  &catalog,
  utils::MainThreadClosureDispatcher &main_thread_dispatcher,
  plugins::PluginHostWindowFactory    window_factory)
    : plugins::PluginFactory (
        plugins::PluginFactory::CommonFactoryDependencies{
          .registry = registry,
          .plugin_catalog = catalog,
          .create_plugin_instance_async_func_ =
            [this] (
              const juce::PluginDescription &,
              double,
              int,
              juce::AudioPluginFormat::PluginCreationCallback callback) {
              callbacks_.push_back (std::move (callback));
            },
          .sample_rate_provider_ = [] () { return units::sample_rate (48000); },
          .buffer_size_provider_ = [] () { return units::samples (1024u); },
          .top_level_window_provider_ = std::move (window_factory),
          .main_thread_dispatcher_ = main_thread_dispatcher }),
      catalog_ (catalog)
{
}

inline const plugins::PluginDescriptor &
TestPluginFactory::add_ladspa_plugin (std::string_view name)
{
  auto descriptor = std::make_unique<plugins::PluginDescriptor> ();
  descriptor->name_ = utils::Utf8String::from_utf8_encoded_string (name);
  descriptor->protocol_ = plugins::Protocol::ProtocolType::LADSPA;
  descriptor->path_or_id_ =
    utils::Utf8String::from_utf8_encoded_string (
      std::string ("/plugins/").append (name))
      .to_path ();
  descriptor->unique_id_ = utils::Utf8String::from_utf8_encoded_string ("9123");
  descriptor->num_audio_ins_ = 2;
  descriptor->num_audio_outs_ = 2;
  const auto &added = *descriptor;
  catalog_.add_descriptor (std::move (descriptor));
  return added;
}

inline void
TestPluginFactory::finish_next ()
{
  assert (!callbacks_.empty ());
  auto callback = std::move (callbacks_.front ());
  callbacks_.erase (callbacks_.begin ());
  callback (std::make_unique<FakeInstance> (), {});
}

inline void
TestPluginFactory::fail_next (const juce::String &error)
{
  assert (!callbacks_.empty ());
  auto callback = std::move (callbacks_.front ());
  callbacks_.erase (callbacks_.begin ());
  callback (nullptr, error);
}

} // namespace zrythm::test_helpers
