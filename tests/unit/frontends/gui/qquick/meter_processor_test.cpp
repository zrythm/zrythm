// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "dsp/audio_port.h"
#include "dsp/port_observation_manager.h"
#include "dsp/port_observer.h"
#include "frontends/gui/qquick/meter_processor.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"

#include <QTimer>

#include "helpers/scoped_qcoreapplication.h"

#include <gtest/gtest.h>

namespace zrythm::frontends::gui::qquick
{

class MeterProcessorTest : public ::testing::Test
{
protected:
  static constexpr units::sample_rate_t sample_rate_{
    units::sample_rate (48000)
  };
  static constexpr units::sample_u32_t block_length_{ units::samples (256u) };

  dsp::AudioPort * make_mono_port ()
  {
    port_refs_.push_back (
      utils::create_object<dsp::AudioPort> (
        registry_, u8"Test", dsp::PortFlow::Output,
        dsp::SpeakerArrangement::mono ()));
    return port_refs_.back ().get_object_as<dsp::AudioPort> ();
  }

  std::unique_ptr<MeterProcessor> make_meter (dsp::Port * port, int channel)
  {
    auto meter = std::make_unique<MeterProcessor> ();
    meter->setSampleRate (sample_rate_.in<int> (units::sample_rate));
    meter->setChannel (channel);
    meter->setPortObservationManager (&manager_);
    meter->setPort (port);
    meter->setActive (true);
    return meter;
  }

  // Pushes @p value-filled samples into the observer ring for channel 0 and
  // drains them into all requester caches (mono data only).
  void push_mono_audio (dsp::Port * port, float value)
  {
    auto * observer = manager_.get_observer (*port);
    ASSERT_NE (observer, nullptr);
    observer->prepare_for_processing (nullptr, sample_rate_, block_length_);

    std::array<float, block_length_.in<size_t> (units::samples)> samples{};
    samples.fill (value);
    EXPECT_TRUE (observer->audio_ring (0).write_multiple (
      samples.data (), samples.size ()));
    manager_.drain_all ();
  }

  test_helpers::ScopedQCoreApplication                   app_;
  utils::ObjectRegistry                                  registry_;
  dsp::PortObservationManager                            manager_{ registry_ };
  std::vector<utils::TypedUuidReference<dsp::AudioPort>> port_refs_;
};

// The observation cache only gains channels once the graph prepares the
// observer. Until then the meter must report silence.
TEST_F (MeterProcessorTest, UnpreparedObserverYieldsSilence)
{
  auto * port = make_mono_port ();

  // right-channel meter (this exact setup crashed out-of-bounds before)
  auto meter = make_meter (port, 1);

  meter->processValues ();

  EXPECT_FLOAT_EQ (meter->currentAmplitude (), 0.f);
  EXPECT_FLOAT_EQ (meter->peakAmplitude (), 0.f);
}

// A meter for a channel beyond what the drained cache contains must report
// silence.
TEST_F (MeterProcessorTest, OutOfRangeChannelYieldsSilence)
{
  auto * port = make_mono_port ();
  auto   meter = make_meter (port, 1);

  push_mono_audio (port, 1.0f);

  meter->processValues ();

  EXPECT_FLOAT_EQ (meter->currentAmplitude (), 0.f);
  EXPECT_FLOAT_EQ (meter->peakAmplitude (), 0.f);
}

TEST_F (MeterProcessorTest, ValidChannelReadsData)
{
  auto * port = make_mono_port ();
  auto   meter = make_meter (port, 0);

  push_mono_audio (port, 1.0f);

  meter->processValues ();

  EXPECT_GT (meter->currentAmplitude (), 0.5f);
}

// The held peak only rises while audio plays and persists after the
// display peak falls back; resetting it clears the held maximum.
TEST_F (MeterProcessorTest, PeakHoldTracksMaximumUntilReset)
{
  auto * port = make_mono_port ();
  auto   meter = make_meter (port, 0);

  push_mono_audio (port, 0.5f);
  meter->processValues ();
  EXPECT_FLOAT_EQ (meter->peakHoldAmplitude (), 0.5f);

  push_mono_audio (port, 1.0f);
  meter->processValues ();
  EXPECT_FLOAT_EQ (meter->peakHoldAmplitude (), 1.0f);

  // The display peak decays towards the quieter level; the held maximum
  // must not follow it
  push_mono_audio (port, 0.25f);
  meter->processValues ();
  EXPECT_FLOAT_EQ (meter->peakHoldAmplitude (), 1.0f);

  meter->resetPeakHold ();
  EXPECT_FLOAT_EQ (meter->peakHoldAmplitude (), 0.f);

  // Quiet audio after the reset must show the new level as the held
  // maximum, not the ghost of the old peak still decaying in the
  // display value
  push_mono_audio (port, 0.25f);
  meter->processValues ();
  EXPECT_FLOAT_EQ (meter->peakHoldAmplitude (), 0.25f);
}

// The update timer only runs while the meter is active and observes a port.
TEST_F (MeterProcessorTest, TimerRunsOnlyWhileActiveAndPortObserved)
{
  auto * port = make_mono_port ();
  auto   meter = std::make_unique<MeterProcessor> ();
  meter->setSampleRate (sample_rate_.in<int> (units::sample_rate));
  meter->setChannel (0);
  meter->setPortObservationManager (&manager_);

  const auto timers = meter->findChildren<QTimer *> ();
  ASSERT_EQ (timers.size (), 1);
  EXPECT_FALSE (timers.front ()->isActive ());

  meter->setPort (port);
  EXPECT_FALSE (timers.front ()->isActive ());

  meter->setActive (true);
  EXPECT_TRUE (timers.front ()->isActive ());

  meter->setPortObservationManager (nullptr);
  EXPECT_FALSE (timers.front ()->isActive ());

  meter->setPortObservationManager (&manager_);
  EXPECT_TRUE (timers.front ()->isActive ());

  meter->setPort (nullptr);
  EXPECT_FALSE (timers.front ()->isActive ());

  meter->setPort (port);
  EXPECT_TRUE (timers.front ()->isActive ());

  meter->setActive (false);
  EXPECT_FALSE (timers.front ()->isActive ());
}

}
