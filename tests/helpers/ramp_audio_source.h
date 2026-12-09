// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <ranges>

#include "dsp/file_audio_source.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "structure/arrangement/audio_clip.h"
#include "utils/audio.h"
#include "utils/iobject_registry.h"
#include "utils/registry_utils.h"
#include "utils/units.h"

namespace zrythm::test_helpers
{

/**
 * @brief Attaches a source to @p clip whose samples count up from 0
 * on each of its two channels.
 *
 * @param num_frames The length of the source, in frames.
 */
inline void
attach_ramp_source (
  utils::IObjectRegistry            &registry,
  dsp::TempoMapWrapper              &tempo_map_wrapper,
  structure::arrangement::AudioClip &clip,
  int                                num_frames)
{
  utils::audio::AudioBuffer frames{ 2, num_frames };
  for (const auto channel : std::views::iota (0, 2))
    {
      for (const auto frame : std::views::iota (0, num_frames))
        {
          frames.setSample (channel, frame, static_cast<float> (frame));
        }
    }
  auto source_ref = utils::create_object<dsp::FileAudioSource> (
    registry, frames, utils::audio::BitDepth::BIT_DEPTH_32,
    units::sample_rate (44100), units::bpm (120.0), u8"RampAudioSource");
  auto source_object_ref =
    utils::create_object<structure::arrangement::AudioSourceObject> (
      registry, tempo_map_wrapper, registry, source_ref);
  clip.set_source (source_object_ref);
}

} // namespace zrythm::test_helpers
