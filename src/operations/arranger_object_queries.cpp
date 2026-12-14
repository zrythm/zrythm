// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <ranges>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "dsp/curve.h"
#include "dsp/position.h"
#include "dsp/timebase.h"
#include "dsp/timestretch_engine.h"
#include "structure/arrangement/audio_clip.h"
#include "structure/arrangement/audio_function.h"
#include "structure/arrangement/automation_point.h"
#include "structure/arrangement/clip.h"
#include "structure/arrangement/colored_object.h"
#include "structure/arrangement/muteable_object.h"
#include "structure/tracks/chord_track.h"
#include "structure/tracks/marker_track.h"
#include "utils/enum_utils.h"

#include <QColor>

#include "operations/arranger_object_queries.h"
#include "operations/param_types.h"

namespace zrythm::operations::detail
{

namespace
{

/** The name of the enumerator @p value, as a parameter takes it. */
template <typename Enum>
  requires std::is_enum_v<Enum>
std::string
enum_name_of (Enum value)
{
  return std::string (magic_enum::enum_name (value));
}

/** The parts of a tick that the key of a list entry counts. */
constexpr double tick_key_parts = 1000.0;

/** The position @p ticks as the sort key of a list entry. */
std::uint64_t
tick_key (double ticks)
{
  const auto parts = std::llround (ticks * tick_key_parts);
  return static_cast<std::uint64_t> (std::max<std::int64_t> (parts, 0));
}

} // namespace

nlohmann::json
describe_clip (const structure::arrangement::Clip &clip)
{
  return {
    { "uuid",         uuid_to_string (clip)                                     },
    { "kind",         std::string (kind_of (clip.type ()))                      },
    { "name",         utf8_of (clip.name ()->name ())                           },
    { "ticks",        structure::arrangement::timeline_ticks (clip).asDouble () },
    { "length_ticks", clip.timelineLengthTicks ()                               },
  };
}

nlohmann::json
describe_audio_transform_entry (
  const structure::arrangement::AudioFunction::Entry &entry)
{
  auto described = nlohmann::json::object ();
  described["start_ticks"] = entry.start.asDouble ();
  described["end_ticks"] = entry.end.asDouble ();
  described["enabled"] = entry.enabled;
  std::visit (
    [&described] (const auto &kind) {
      using K = std::decay_t<decltype (kind)>;
      described["kind"] = function_wire_name (K::kId);
      for (const auto &param : K::params ())
        {
          described[std::string (param.id.view ())] =
            function_param_value (param.spec, param.get (kind));
        }
      if constexpr (requires { kind.gain; })
        {
          described["gain"] = kind.gain;
        }
    },
    entry.kind);
  return described;
}

nlohmann::json
describe_clip_details (const structure::arrangement::Clip &clip)
{
  auto described = describe_clip (clip);
  described["content_length_ticks"] = clip.length ()->ticks ();
  described["clip_start_ticks"] = clip.clipStartPosition ()->ticks ();
  described["loop_start_ticks"] = clip.loopStartPosition ()->ticks ();
  described["loop_end_ticks"] = clip.loopEndPosition ()->ticks ();
  described["looped"] = clip.looped ();
  described["muted"] = clip.mute () != nullptr && clip.mute ()->muted ();
  const auto * color_obj = clip.color ();
  described["color"] =
    (color_obj != nullptr && color_obj->useColor ())
      ? nlohmann::json (utf8_of (color_obj->color ().name (QColor::HexRgb)))
      : nlohmann::json (nullptr);
  const auto * timebase_provider = clip.timebaseProvider ();
  described["timebase_override"] =
    (timebase_provider != nullptr
     && timebase_provider->overrideValue ().has_value ())
      ? nlohmann::json (enum_name_of (*timebase_provider->overrideValue ()))
      : nlohmann::json (nullptr);
  described["effective_timebase"] =
    timebase_provider != nullptr
      ? nlohmann::json (enum_name_of (timebase_provider->effectiveTimebase ()))
      : nlohmann::json (nullptr);
  if (
    const auto * audio =
      qobject_cast<const structure::arrangement::AudioClip *> (&clip))
    {
      described["timestretch_mode"] = enum_name_of (audio->stretchAlgorithm ());
      auto entries = nlohmann::json::array ();
      for (const auto &entry : audio->transform_entries ())
        {
          entries.push_back (describe_audio_transform_entry (entry));
        }
      described["transform_entries"] = std::move (entries);
    }
  return described;
}

ListEntry::ListEntry (
  double                           ticks,
  std::string                      object_uuid,
  std::function<nlohmann::json ()> describe_fn)
    : key (tick_key (ticks)), uuid (std::move (object_uuid)),
      describe (std::move (describe_fn))
{
}

void
sort_entries (std::vector<ListEntry> &entries)
{
  std::ranges::sort (entries, {}, [] (const ListEntry &entry) {
    return std::tie (entry.key, entry.uuid);
  });
}

nlohmann::json
page_of (
  std::vector<ListEntry> entries,
  LimitParam             limit,
  const CursorParam     &cursor,
  std::uint64_t          revision)
{
  sort_entries (entries);
  PageBuilder page (limit, cursor, revision);
  const auto  total = static_cast<std::uint64_t> (entries.size ());
  for (auto &entry : entries)
    {
      page.consider (entry.key, entry.uuid, [&entry] {
        return entry.describe ();
      });
    }
  return page.finish (total);
}

std::vector<nlohmann::json>
items_of (std::vector<ListEntry> entries)
{
  sort_entries (entries);
  return entries | std::views::transform ([] (const ListEntry &entry) {
           return entry.describe ();
         })
         | std::ranges::to<std::vector> ();
}

std::vector<ListEntry>
entries_of_clip (const structure::arrangement::Clip &clip)
{
  using structure::arrangement::AutomationClip;
  using structure::arrangement::AutomationPoint;
  using structure::arrangement::ChordClip;
  using structure::arrangement::ChordObject;
  using structure::arrangement::MidiClip;
  using structure::arrangement::MidiControlEvent;
  using structure::arrangement::MidiNote;

  std::vector<ListEntry> entries;
  if (const auto * midi = qobject_cast<const MidiClip *> (&clip))
    {
      entries.append_range (entries_of<MidiNote> (*midi, describe_midi_note));
      entries.append_range (
        entries_of<MidiControlEvent> (*midi, describe_midi_control_event));
    }
  else if (const auto * chord_clip = qobject_cast<const ChordClip *> (&clip))
    {
      entries.append_range (
        entries_of<ChordObject> (*chord_clip, describe_chord_object));
    }
  else if (
    const auto * automation_clip = qobject_cast<const AutomationClip *> (&clip))
    {
      entries.append_range (
        entries_of<AutomationPoint> (
          *automation_clip, describe_automation_point));
    }
  return entries;
}

std::vector<ListEntry>
marker_entries (const structure::tracks::Track &track)
{
  using structure::arrangement::ArrangerObjectOwner;
  using structure::arrangement::Marker;

  std::vector<ListEntry> entries;
  if (
    const auto * owner =
      dynamic_cast<const ArrangerObjectOwner<Marker> *> (&track))
    {
      entries.append_range (entries_of<Marker> (*owner, describe_marker));
    }
  return entries;
}

std::vector<ListEntry>
scale_entries (const structure::tracks::Track &track)
{
  using structure::arrangement::ArrangerObjectOwner;
  using structure::arrangement::ScaleObject;

  std::vector<ListEntry> entries;
  if (
    const auto * owner =
      dynamic_cast<const ArrangerObjectOwner<ScaleObject> *> (&track))
    {
      entries.append_range (entries_of<ScaleObject> (*owner, describe_scale));
    }
  return entries;
}

std::vector<ListEntry>
tempo_entries (const structure::arrangement::TempoObjectManager &manager)
{
  using structure::arrangement::ArrangerObjectOwner;
  using structure::arrangement::TempoObject;
  using structure::arrangement::TimeSignatureObject;

  std::vector<ListEntry> entries;
  entries.append_range (
    entries_of<TempoObject> (
      static_cast<const ArrangerObjectOwner<TempoObject> &> (manager),
      describe_tempo));
  entries.append_range (
    entries_of<TimeSignatureObject> (
      static_cast<const ArrangerObjectOwner<TimeSignatureObject> &> (manager),
      describe_time_signature));
  return entries;
}

std::vector<nlohmann::json>
owned_objects_of_track (const structure::tracks::Track &track)
{
  using structure::arrangement::ArrangerObjectOwner;
  using structure::arrangement::ChordClip;

  auto entries = marker_entries (track);
  entries.append_range (scale_entries (track));
  if (
    const auto * owner =
      dynamic_cast<const ArrangerObjectOwner<ChordClip> *> (&track))
    {
      entries.append_range (entries_of<ChordClip> (*owner, describe_clip));
    }
  return items_of (std::move (entries));
}

nlohmann::json
describe_marker (const structure::arrangement::Marker &marker)
{
  return {
    { "uuid",        uuid_to_string (marker)                                     },
    { "kind",        std::string (kinds::marker)                                 },
    { "name",        utf8_of (marker.name ()->name ())                           },
    { "ticks",       structure::arrangement::timeline_ticks (marker).asDouble () },
    { "marker_type", enum_name_of (marker.markerType ())                         },
  };
}

nlohmann::json
describe_scale (const structure::arrangement::ScaleObject &scale_object)
{
  const auto * scale = scale_object.scale ();
  return {
    { "uuid",       uuid_to_string (scale_object)                      },
    { "kind",       std::string (kinds::scale)                         },
    { "ticks",
     structure::arrangement::timeline_ticks (scale_object).asDouble () },
    { "root_note",  enum_name_of (scale->rootKey ())                   },
    { "scale_type", enum_name_of (scale->scaleType ())                 },
    { "muted",
     scale_object.mute () != nullptr && scale_object.mute ()->muted () },
  };
}

nlohmann::json
describe_tempo (const structure::arrangement::TempoObject &tempo)
{
  return {
    { "uuid",       uuid_to_string (tempo)                                     },
    { "kind",       std::string (kinds::tempo)                                 },
    { "ticks",      structure::arrangement::timeline_ticks (tempo).asDouble () },
    { "bpm",        tempo.tempo ()                                             },
    { "curve_type", enum_name_of (tempo.curve ())                              },
  };
}

nlohmann::json
describe_time_signature (
  const structure::arrangement::TimeSignatureObject &time_signature)
{
  return {
    { "uuid",        uuid_to_string (time_signature)                     },
    { "kind",        std::string (kinds::time_signature)                 },
    { "ticks",
     structure::arrangement::timeline_ticks (time_signature).asDouble () },
    { "numerator",   time_signature.numerator ()                         },
    { "denominator", time_signature.denominator ()                       },
  };
}

nlohmann::json
describe_midi_note (const structure::arrangement::MidiNote &note)
{
  return {
    { "uuid",         uuid_to_string (note)                             },
    { "kind",         std::string (kinds::midi_note)                    },
    { "ticks",        note.position ()->ticks ()                        },
    { "length_ticks", note.length ()->ticks ()                          },
    { "pitch",        note.pitch ()                                     },
    { "velocity",     note.velocity ()                                  },
    { "midi_channel", note.midiChannel ()                               },
    { "muted",        note.mute () != nullptr && note.mute ()->muted () },
  };
}

nlohmann::json
describe_midi_control_event (
  const structure::arrangement::MidiControlEvent &event)
{
  return {
    { "uuid",       uuid_to_string (event)                  },
    { "kind",       std::string (kinds::midi_control_event) },
    { "ticks",      event.position ()->ticks ()             },
    { "event_type", enum_name_of (event.controlType ())     },
    { "channel",    event.channel ()                        },
    { "controller", event.controller ()                     },
    { "value",      event.value ()                          },
  };
}

nlohmann::json
describe_chord_object (const structure::arrangement::ChordObject &chord_object)
{
  const auto * chord = chord_object.chordDescriptor ();
  auto         described = nlohmann::json{
    { "uuid",         uuid_to_string (chord_object)        },
    { "kind",         std::string (kinds::chord_object)    },
    { "ticks",        chord_object.position ()->ticks ()   },
    { "root_note",    enum_name_of (chord->rootNote ())    },
    { "chord_type",   enum_name_of (chord->chordType ())   },
    { "chord_accent", enum_name_of (chord->chordAccent ()) },
    { "inversion",    chord->inversion ()                  },
  };
  described["bass_note"] =
    chord->hasBass ()
      ? nlohmann::json (enum_name_of (chord->bassNote ()))
      : nlohmann::json (nullptr);
  described["muted"] =
    chord_object.mute () != nullptr && chord_object.mute ()->muted ();
  return described;
}

nlohmann::json
describe_automation_point (const structure::arrangement::AutomationPoint &point)
{
  return {
    { "uuid",            uuid_to_string (point)                          },
    { "kind",            std::string (kinds::automation_point)           },
    { "ticks",           point.position ()->ticks ()                     },
    { "value",           point.value ()                                  },
    { "curve_algorithm", enum_name_of (point.curveOpts ()->algorithm ()) },
    { "curve_curviness", point.curveOpts ()->curviness ()                },
  };
}

} // namespace zrythm::operations::detail

namespace zrythm::operations
{

std::vector<Operation>
make_arranger_object_queries ()
{
  return {
    Operation{ clip_get_operation () },
    Operation{ marker_list_operation () },
    Operation{ scale_list_operation () },
    Operation{ tempo_list_operation () },
  };
}

} // namespace zrythm::operations
