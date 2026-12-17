// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <cstddef>
#include <ranges>

#include "dsp/audio_port.h"
#include "dsp/port_observation_manager.h"
#include "dsp/port_observer.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"

#include "helpers/scoped_qguiapplication.h"

#include <gtest/gtest.h>

namespace zrythm::test_helpers
{

/**
 * @brief Test fixture with a stereo audio port whose observers receive the
 * samples a test pushes.
 *
 * The fixture owns a GUI application, a registry and a port observation
 * manager. push_samples() writes one block into the observer ring buffers
 * of the port and drains them into the observation caches.
 */
class PortObservationTestFixture : public ::testing::Test
{
protected:
  static constexpr units::sample_rate_t sample_rate_{
    units::sample_rate (48000)
  };
  static constexpr units::sample_u32_t block_length_{ units::samples (256u) };

  PortObservationTestFixture ()
      : port_ref_ (
          utils::create_object<dsp::AudioPort> (
            registry_,
            u8"Test",
            dsp::PortFlow::Output,
            dsp::SpeakerArrangement::stereo ())),
        port_ (port_ref_.get_object_as<dsp::AudioPort> ())
  {
  }

  /**
   * @brief Delivers one block of @p value on both channels to the
   * observers of the port.
   */
  void push_samples (float value)
  {
    auto * observer = manager_.get_observer (*port_);
    ASSERT_NE (observer, nullptr);
    observer->prepare_for_processing (nullptr, sample_rate_, block_length_);

    std::array<float, block_length_.in<std::size_t> (units::samples)> samples{};
    samples.fill (value);
    for (const auto channel : std::views::iota (0, observer->num_channels ()))
      {
        EXPECT_TRUE (observer->audio_ring (channel).write_multiple (
          samples.data (), samples.size ()));
      }
    manager_.drain_all ();
  }

  ScopedQGuiApplication                     gui_app_;
  utils::ObjectRegistry                     registry_;
  dsp::PortObservationManager               manager_{ registry_ };
  utils::TypedUuidReference<dsp::AudioPort> port_ref_;
  dsp::AudioPort *                          port_{};
};
}
