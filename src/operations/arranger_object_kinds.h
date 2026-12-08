// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <string_view>

#include "structure/arrangement/arranger_object.h"

namespace zrythm::operations::detail
{

/**
 * The kinds of the arranger objects in reports.
 *
 * A report names an object it created or changed by its UUID and its
 * kind, and the description of an object carries the same kind.
 */
namespace kinds
{
inline constexpr std::string_view marker = "marker";
inline constexpr std::string_view tempo = "tempo";
inline constexpr std::string_view time_signature = "time_signature";
inline constexpr std::string_view midi_clip = "midi_clip";
inline constexpr std::string_view audio_clip = "audio_clip";
inline constexpr std::string_view chord_clip = "chord_clip";
inline constexpr std::string_view automation_clip = "automation_clip";
inline constexpr std::string_view scale = "scale";
inline constexpr std::string_view midi_note = "midi_note";
inline constexpr std::string_view automation_point = "automation_point";
inline constexpr std::string_view chord_object = "chord_object";
inline constexpr std::string_view midi_control_event = "midi_control_event";
inline constexpr std::string_view audio_source_object = "audio_source_object";
} // namespace kinds

/** The kind of an arranger object of @p type, one of kinds. */
constexpr std::string_view
kind_of (structure::arrangement::ArrangerObject::Type type)
{
  using structure::arrangement::ArrangerObject;
  switch (type)
    {
    case ArrangerObject::Type::MidiClip:
      return kinds::midi_clip;
    case ArrangerObject::Type::AudioClip:
      return kinds::audio_clip;
    case ArrangerObject::Type::ChordClip:
      return kinds::chord_clip;
    case ArrangerObject::Type::AutomationClip:
      return kinds::automation_clip;
    case ArrangerObject::Type::MidiControlEvent:
      return kinds::midi_control_event;
    case ArrangerObject::Type::MidiNote:
      return kinds::midi_note;
    case ArrangerObject::Type::ChordObject:
      return kinds::chord_object;
    case ArrangerObject::Type::ScaleObject:
      return kinds::scale;
    case ArrangerObject::Type::Marker:
      return kinds::marker;
    case ArrangerObject::Type::AutomationPoint:
      return kinds::automation_point;
    case ArrangerObject::Type::AudioSourceObject:
      return kinds::audio_source_object;
    case ArrangerObject::Type::TempoObject:
      return kinds::tempo;
    case ArrangerObject::Type::TimeSignatureObject:
      return kinds::time_signature;
    }
  return {};
}

} // namespace zrythm::operations::detail
