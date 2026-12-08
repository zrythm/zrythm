// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <optional>
#include <ranges>
#include <string_view>
#include <utility>
#include <vector>

#include "dsp/musical_scale.h"
#include "dsp/tick_types.h"
#include "frontends/gui/backend/arranger_object_creator.h"
#include "utils/iobject_registry.h"
#include "utils/logger.h"
#include "utils/units.h"
#include "utils/utf8_string.h"
#include "utils/views.h"

#include "operations/arranger_object_operations.h"
#include "operations/operation_dispatcher.h"
#include "operations/param_types.h"
#include <fmt/format.h>

namespace zrythm::frontends::gui
{

namespace
{

/** The registry the operations of the session register objects in. */
utils::IObjectRegistry &
registry_of (operations::OperationDispatcher &dispatcher)
{
  return dispatcher.environment ().object_registry ();
}

/** The position @p ticks on the timeline. */
dsp::TimelineTick
timeline_position (double ticks)
{
  return dsp::TimelineTick{ units::ticks (ticks) };
}

/** The position @p ticks from the start of a clip. */
dsp::ContentTick
clip_position (double ticks)
{
  return dsp::ContentTick{ units::ticks (ticks) };
}

/**
 * The object an applied report names under @p key, or null when the
 * report did not apply or names no object of type @p T.
 */
template <typename T>
T *
created_object (
  const operations::OperationReport &report,
  std::string_view                   key,
  utils::IObjectRegistry            &registry)
{
  const auto uuid = operations::detail::added_uuid (report, key);
  if (!uuid.has_value ())
    {
      return nullptr;
    }
  return qobject_cast<T *> (registry.find_by_raw_uuid (*uuid));
}

} // namespace

void
ArrangerObjectCreator::announce_failure (
  std::string_view                   what,
  const operations::OperationReport &report)
{
  if (report.applied ())
    {
      return;
    }
  const auto message = fmt::format ("{} failed: {}", what, report.message);
  z_warning ("{}", message);
  Q_EMIT refused (
    utils::Utf8String::from_utf8_encoded_string (message).to_qstring ());
}

structure::arrangement::Marker *
ArrangerObjectCreator::addMarker (
  structure::tracks::MarkerTrack * markerTrack,
  const QString                   &name,
  double                           startTicks)
{
  const auto report = operation_dispatcher_.invoke (
    operations::marker_add_operation (), markerTrack,
    utils::Utf8String::from_qstring (name), timeline_position (startTicks));
  announce_failure ("Adding the marker", report);
  return created_object<structure::arrangement::Marker> (
    report, operations::detail::result_keys::marker,
    registry_of (operation_dispatcher_));
}

structure::arrangement::TempoObject *
ArrangerObjectCreator::addTempoObject (
  double                            bpm,
  dsp::TempoEventWrapper::CurveType curveType,
  double                            startTicks)
{
  const auto report = operation_dispatcher_.invoke (
    operations::tempo_add_operation (), timeline_position (startTicks), bpm,
    curveType);
  announce_failure ("Adding the tempo event", report);
  return created_object<structure::arrangement::TempoObject> (
    report, operations::detail::result_keys::tempo,
    registry_of (operation_dispatcher_));
}

structure::arrangement::TimeSignatureObject *
ArrangerObjectCreator::
  addTimeSignatureObject (int numerator, int denominator, double startTicks)
{
  const auto report = operation_dispatcher_.invoke (
    operations::tempo_add_time_signature_operation (),
    timeline_position (startTicks), numerator, denominator);
  announce_failure ("Adding the time signature event", report);
  return created_object<structure::arrangement::TimeSignatureObject> (
    report, operations::detail::result_keys::time_signature,
    registry_of (operation_dispatcher_));
}

structure::arrangement::MidiClip *
ArrangerObjectCreator::addEmptyMidiClip (
  structure::tracks::TrackLane * lane,
  double                         startTicks)
{
  const auto report = operation_dispatcher_.invoke (
    operations::clip_add_midi_operation (), lane,
    timeline_position (startTicks), std::nullopt, std::nullopt, std::nullopt);
  announce_failure ("Adding the MIDI clip", report);
  return created_object<structure::arrangement::MidiClip> (
    report, operations::detail::result_keys::midi_clip,
    registry_of (operation_dispatcher_));
}

structure::arrangement::MidiClip *
ArrangerObjectCreator::addEmptyMidiClipToClip (
  structure::scenes::ClipSlot * clipSlot)
{
  const auto report = operation_dispatcher_.invoke (
    operations::clip_add_midi_operation (), clipSlot, std::nullopt,
    std::nullopt, std::nullopt, std::nullopt);
  announce_failure ("Adding the MIDI clip to the clip slot", report);
  return created_object<structure::arrangement::MidiClip> (
    report, operations::detail::result_keys::midi_clip,
    registry_of (operation_dispatcher_));
}

structure::arrangement::ChordClip *
ArrangerObjectCreator::addEmptyChordClip (
  structure::tracks::ChordTrack * track,
  double                          startTicks)
{
  const auto report = operation_dispatcher_.invoke (
    operations::clip_add_chord_operation (), track,
    timeline_position (startTicks), std::nullopt, std::nullopt);
  announce_failure ("Adding the chord clip", report);
  return created_object<structure::arrangement::ChordClip> (
    report, operations::detail::result_keys::chord_clip,
    registry_of (operation_dispatcher_));
}

structure::arrangement::ScaleObject *
ArrangerObjectCreator::addScaleObject (
  structure::tracks::ChordTrack * track,
  double                          startTicks)
{
  const auto report = operation_dispatcher_.invoke (
    operations::scale_add_operation (), track, timeline_position (startTicks),
    dsp::MusicalNote::A, dsp::MusicalScale::ScaleType::Aeolian);
  announce_failure ("Adding the scale", report);
  return created_object<structure::arrangement::ScaleObject> (
    report, operations::detail::result_keys::scale,
    registry_of (operation_dispatcher_));
}

structure::arrangement::AutomationClip *
ArrangerObjectCreator::addEmptyAutomationClip (
  structure::tracks::Track *           track,
  structure::tracks::AutomationTrack * automationTrack,
  double                               startTicks)
{
  const auto report = operation_dispatcher_.invoke (
    operations::clip_add_automation_operation (), track, automationTrack,
    timeline_position (startTicks), std::nullopt, std::nullopt);
  announce_failure ("Adding the automation clip", report);
  return created_object<structure::arrangement::AutomationClip> (
    report, operations::detail::result_keys::automation_clip,
    registry_of (operation_dispatcher_));
}

structure::arrangement::MidiNote *
ArrangerObjectCreator::addMidiNote (
  structure::arrangement::MidiClip * clip,
  double                             startTicks,
  int                                pitch)
{
  const auto report = operation_dispatcher_.invoke (
    operations::note_add_operation (), clip, clip_position (startTicks), pitch,
    std::nullopt, std::nullopt, std::nullopt);
  announce_failure ("Adding the MIDI note", report);
  return created_object<structure::arrangement::MidiNote> (
    report, operations::detail::result_keys::midi_note,
    registry_of (operation_dispatcher_));
}

structure::arrangement::AutomationPoint *
ArrangerObjectCreator::addAutomationPoint (
  structure::arrangement::AutomationClip * clip,
  double                                   startTicks,
  double                                   value)
{
  const auto report = operation_dispatcher_.invoke (
    operations::automation_add_point_operation (), clip,
    clip_position (startTicks), value);
  announce_failure ("Adding the automation point", report);
  return created_object<structure::arrangement::AutomationPoint> (
    report, operations::detail::result_keys::automation_point,
    registry_of (operation_dispatcher_));
}

structure::arrangement::ChordObject *
ArrangerObjectCreator::addChordObjectFromFields (
  structure::arrangement::ChordClip * clip,
  double                              startTicks,
  dsp::MusicalNote                    rootNote,
  dsp::ChordType                      chordType,
  dsp::ChordAccent                    chordAccent,
  bool                                hasBass,
  dsp::MusicalNote                    bassNote,
  int                                 inversion)
{
  std::optional<dsp::MusicalNote> bass_note;
  if (hasBass)
    {
      bass_note = bassNote;
    }
  const auto report = operation_dispatcher_.invoke (
    operations::chord_add_operation (), clip, clip_position (startTicks),
    rootNote, chordType, chordAccent, bass_note, inversion);
  announce_failure ("Adding the chord object", report);
  return created_object<structure::arrangement::ChordObject> (
    report, operations::detail::result_keys::chord_object,
    registry_of (operation_dispatcher_));
}

structure::arrangement::ChordObject *
ArrangerObjectCreator::addChordObjectFromDescriptor (
  structure::arrangement::ChordClip * clip,
  double                              startTicks,
  dsp::ChordDescriptor *              descriptor)
{
  if (descriptor == nullptr)
    {
      return nullptr;
    }
  return addChordObjectFromFields (
    clip, startTicks, descriptor->rootNote (), descriptor->chordType (),
    descriptor->chordAccent (), descriptor->hasBass (),
    descriptor->hasBass () ? descriptor->bassNote () : dsp::MusicalNote::C,
    descriptor->inversion ());
}

void
ArrangerObjectCreator::editChordObjectsDescriptor (
  QVariantList     chordObjects,
  dsp::MusicalNote rootNote,
  dsp::ChordType   chordType,
  dsp::ChordAccent chordAccent,
  bool             hasBass,
  dsp::MusicalNote bassNote,
  int              inversion)
{
  const auto objects =
    chordObjects | std::views::transform ([] (const QVariant &variant) {
      return variant.value<structure::arrangement::ChordObject *> ();
    })
    | utils::views::filter_null | std::ranges::to<std::vector> ();
  if (objects.empty ())
    {
      return;
    }
  std::optional<dsp::MusicalNote> bass_note;
  if (hasBass)
    {
      bass_note = bassNote;
    }
  announce_failure (
    "Editing the chord",
    operation_dispatcher_.invoke (
      operations::chord_set_descriptor_operation (), std::move (objects),
      rootNote, chordType, chordAccent, bass_note, inversion));
}

} // namespace zrythm::frontends::gui
