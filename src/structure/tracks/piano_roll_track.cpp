// SPDX-FileCopyrightText: © 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cstdint>

#include "structure/tracks/piano_roll_track.h"

#include <nlohmann/json.hpp>

namespace zrythm::structure::tracks
{
PianoRollTrackMixin::PianoRollTrackMixin (QObject * parent) : QObject (parent)
{
}

void
init_from (
  PianoRollTrackMixin       &obj,
  const PianoRollTrackMixin &other,
  utils::ObjectCloneType     clone_type)
{
  obj.drum_mode_ = other.drum_mode_;
  obj.midi_channels_ = other.midi_channels_;
  obj.setMidiChannel (other.midi_ch_);
  obj.setPassthroughMidiInput (other.passthrough_midi_input_);
}

void
to_json (nlohmann::json &j, const PianoRollTrackMixin &track)
{
  j[PianoRollTrackMixin::kDrumModeKey] = track.drum_mode_;
  j[PianoRollTrackMixin::kMidiChKey] = track.midi_ch_;
  j[PianoRollTrackMixin::kPassthroughMidiInputKey] =
    track.passthrough_midi_input_;
  if (track.midi_channels_)
    {
      j[PianoRollTrackMixin::kMidiChannelsKey] = track.midi_channels_;
    }
}

void
from_json (const nlohmann::json &j, PianoRollTrackMixin &track)
{
  j.at (PianoRollTrackMixin::kDrumModeKey).get_to (track.drum_mode_);
  std::uint8_t midi_ch = 0;
  j.at (PianoRollTrackMixin::kMidiChKey).get_to (midi_ch);
  track.setMidiChannel (midi_ch);
  bool passthrough_midi_input{};
  j.at (PianoRollTrackMixin::kPassthroughMidiInputKey)
    .get_to (passthrough_midi_input);
  track.setPassthroughMidiInput (passthrough_midi_input);
  if (j.contains (PianoRollTrackMixin::kMidiChannelsKey))
    {
      j.at (PianoRollTrackMixin::kMidiChannelsKey).get_to (track.midi_channels_);
    }
}
}
