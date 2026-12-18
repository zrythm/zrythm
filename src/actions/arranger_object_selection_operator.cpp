// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "utils/format_qt.h"

#include "actions/arranger_object_selection_operator.h"
#include "commands/resize_arranger_objects_command.h"
#include "dsp/content_time_warp.h"
#include "dsp/tick_types.h"
#include "dsp/timebase.h"
#include "dsp/timestretch_engine.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/audio_clip.h"
#include "structure/arrangement/audio_function.h"
#include "structure/arrangement/automation_function.h"
#include "structure/arrangement/midi_function.h"
#include "utils/color.h"
#include "utils/logger.h"
#include "utils/math_utils.h"
#include "utils/units.h"
#include "utils/utf8_string.h"
#include "utils/variant_helpers.h"
#include "utils/views.h"

#include <QObject>
#include <QStringList>
#include <QVariantList>

#include "operations/arranger_object_operations.h"
#include "operations/arranger_operations.h"
#include "operations/operation.h"
#include "operations/operation_dispatcher.h"
#include "operations/param_types.h"
#include <nlohmann/json.hpp>

namespace zrythm::actions
{

/** The reason of an operation report that did not apply, as text for a
 * signal. */
static QString
report_reason_of (const operations::OperationReport &report)
{
  return utils::Utf8String::from_utf8_encoded_string (report.message)
    .to_qstring ();
}

/** Extracts an array of UUID strings from @p result under @p key. */
static QVariantList
extract_uuid_list (const nlohmann::json &result, std::string_view key)
{
  QVariantList ids;
  if (const auto it = result.find (key); it != result.end () && it->is_array ())
    {
      ids.reserve (static_cast<qsizetype> (it->size ()));
      for (const auto &entry : *it)
        {
          if (entry.is_string ())
            {
              ids.push_back (
                utils::Utf8String::from_utf8_encoded_string (
                  entry.get_ref<const std::string &> ())
                  .to_qstring ());
            }
        }
    }
  return ids;
}

ArrangerObjectSelectionOperator::ArrangerObjectSelectionOperator (
  undo::UndoStack                 &undoStack,
  operations::OperationDispatcher &operation_dispatcher,
  TrackForObjectProvider           trackForObjectProvider,
  services::Clipboard             &clipboard,
  QObject *                        parent)
    : QObject (parent), undo_stack_ (undoStack),
      operation_dispatcher_ (operation_dispatcher),
      track_for_object_provider_ (std::move (trackForObjectProvider)),
      clipboard_ (clipboard)
{
  QObject::connect (
    &clipboard_, &services::Clipboard::payloadChanged, this,
    [this] () { Q_EMIT canPasteObjectsChanged (); });
  // The undo stack reports each closed macro, so the next macro reports
  // its first refused deletion again
  QObject::connect (
    &undo_stack_, &undo::UndoStack::canUndoChanged, this, [this] () {
      if (!undo_stack_.macroActive ())
        delete_refusal_emitted_ = false;
    });
}

bool
ArrangerObjectSelectionOperator::moveByTicks (
  QItemSelectionModel * selectionModel,
  double                tick_delta)
{
  if (tick_delta == 0.0)
    {
      // No movement needed
      return true;
    }

  // Extract selected objects from selection model
  auto selected_objects = extractSelectedObjects (selectionModel);
  if (selected_objects.empty ())
    {
      z_warning ("No objects selected for movement");
      return false;
    }

  const auto report = operation_dispatcher_.invoke (
    operations::arranger_move_operation (), live_objects (selected_objects),
    units::ticks (tick_delta));
  if (report.applied ())
    return true;
  log_edit_problem ("Moving objects", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::moveNotesByPitch (
  QItemSelectionModel * selectionModel,
  int                   pitch_delta)
{
  if (pitch_delta == 0)
    {
      // No movement needed
      return true;
    }

  // Extract selected objects from selection model
  auto selected_objects = extractSelectedObjects (selectionModel);
  if (selected_objects.empty ())
    {
      z_warning ("No objects selected for movement");
      return false;
    }

  std::vector<structure::arrangement::MidiNote *> notes;
  for (const auto &obj_ref : selected_objects)
    {
      auto * note = obj_ref.get_object_as<structure::arrangement::MidiNote> ();
      if (note == nullptr)
        {
          z_warning ("The selection holds an object that is not a MIDI note");
          return false;
        }
      notes.push_back (note);
    }

  const auto report = operation_dispatcher_.invoke (
    operations::note_transpose_operation (), std::move (notes), pitch_delta);
  if (report.applied ())
    return true;
  log_edit_problem ("Moving objects", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::changeVelocities (
  QItemSelectionModel * selectionModel,
  int                   velocity_delta)
{
  if (velocity_delta == 0)
    {
      return true;
    }

  auto selected_objects = extractSelectedObjects (selectionModel);
  auto notes =
    live_objects (selected_objects)
    | utils::views::qobject_cast_and_filter<structure::arrangement::MidiNote>
    | std::ranges::to<std::vector> ();
  if (notes.empty ())
    {
      z_debug ("No MIDI notes selected for velocity change");
      return false;
    }

  const int  clamped_delta = std::clamp (velocity_delta, -127, 127);
  const auto report = operation_dispatcher_.invoke (
    operations::note_shift_velocities_operation (), std::move (notes),
    clamped_delta);
  if (report.applied ())
    return true;
  log_edit_problem ("Shifting note velocities", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::rampVelocities (
  QItemSelectionModel *              selectionModel,
  structure::arrangement::MidiClip * clip,
  double                             start_ticks,
  double                             start_value,
  double                             end_ticks,
  double                             end_value)
{
  // Collect the target notes: the selected MIDI notes, or, when none are
  // selected, all notes of the given clip inside the line's tick span
  if (selectionModel == nullptr)
    {
      z_debug ("No selection model given; velocity ramp is a no-op");
      return false;
    }

  auto target_notes =
    live_objects (extractSelectedObjects (selectionModel))
    | utils::views::qobject_cast_and_filter<structure::arrangement::MidiNote>
    | std::ranges::to<std::vector> ();
  if (target_notes.empty ())
    {
      if (clip == nullptr)
        {
          z_debug ("No notes selected for velocity ramp");
          return false;
        }
      const double span_start = std::min (start_ticks, end_ticks);
      const double span_end = std::max (start_ticks, end_ticks);
      for (
        auto * note :
        clip->structure::arrangement::ArrangerObjectOwner<
          structure::arrangement::MidiNote>::get_sorted_children_view ())
        {
          const double note_ticks =
            structure::arrangement::timeline_ticks (*note).asDouble ();
          if (note_ticks >= span_start && note_ticks <= span_end)
            {
              target_notes.push_back (note);
            }
        }
      if (target_notes.empty ())
        {
          z_debug ("No notes inside the velocity ramp span");
          return false;
        }
    }

  const auto clamp_velocity = [] (double value) {
    return std::clamp (static_cast<int> (std::lround (value)), 0, 127);
  };
  const auto report = operation_dispatcher_.invoke (
    operations::note_ramp_velocities_operation (), std::move (target_notes),
    dsp::TimelineTick{ units::ticks (start_ticks) },
    clamp_velocity (start_value), dsp::TimelineTick{ units::ticks (end_ticks) },
    clamp_velocity (end_value));
  if (report.applied ())
    return true;
  log_edit_problem ("Ramping velocities", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::applyMidiFunction (
  QItemSelectionModel * selectionModel,
  const QString        &function_id,
  const QVariantMap    &options)
{
  using structure::arrangement::MidiFunction;
  using structure::arrangement::MidiNote;

  const auto kind = MidiFunction::kind_from_id (
    utils::Utf8String::from_qstring (function_id).view ());
  if (!kind)
    {
      refuse_operation (QObject::tr ("Unknown function %1").arg (function_id));
      return false;
    }

  auto notes =
    live_objects (extractSelectedObjects (selectionModel))
    | utils::views::qobject_cast_and_filter<MidiNote>
    | std::ranges::to<std::vector> ();
  if (notes.empty ())
    {
      refuse_operation (QObject::tr ("No MIDI notes selected"));
      return false;
    }

  // Fill the kind's parameters from the options, refusing unknown keys
  // and values outside the declared ranges
  MidiFunction::Kind configured = *kind;
  const auto         applied = std::visit (
    [&options] (auto &params) {
      using K = std::decay_t<decltype (params)>;
      return structure::arrangement::apply_options (
        options, params, K::params ());
    },
    configured);
  if (!applied)
    {
      refuse_operation (applied.error ().to_qstring ());
      return false;
    }

  const auto report = operation_dispatcher_.invoke (
    operations::midi_apply_function_operation (), std::move (notes),
    std::move (configured));
  if (report.applied ())
    return true;
  report_operation_problem ("Applying MIDI function", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::applyAutomationFunction (
  QItemSelectionModel * selectionModel,
  const QString        &function_id)
{
  using structure::arrangement::AutomationFunction;
  using structure::arrangement::AutomationPoint;

  const auto kind = AutomationFunction::kind_from_id (
    utils::Utf8String::from_qstring (function_id).view ());
  if (!kind)
    {
      refuse_operation (QObject::tr ("Unknown function %1").arg (function_id));
      return false;
    }

  auto points =
    live_objects (extractSelectedObjects (selectionModel))
    | utils::views::qobject_cast_and_filter<AutomationPoint>
    | std::ranges::to<std::vector> ();
  if (points.empty ())
    {
      refuse_operation (QObject::tr ("No automation points selected"));
      return false;
    }

  const auto report = operation_dispatcher_.invoke (
    operations::automation_apply_function_operation (), std::move (points),
    *kind);
  if (report.applied ())
    return true;
  report_operation_problem ("Applying automation function", report);
  return false;
}

structure::arrangement::AudioClip *
ArrangerObjectSelectionOperator::require_audio_clip (
  structure::arrangement::Clip * clip)
{
  auto * audio_clip = qobject_cast<structure::arrangement::AudioClip *> (clip);
  if (audio_clip == nullptr)
    {
      refuse_operation (QObject::tr ("The clip is not an audio clip"));
    }
  return audio_clip;
}

bool
ArrangerObjectSelectionOperator::applyAudioFunction (
  structure::arrangement::Clip * clip,
  double                         selection_start_tick,
  double                         selection_end_tick,
  const QString                 &function_id,
  const QVariantMap             &options)
{
  namespace AudioFunction = structure::arrangement::AudioFunction;

  auto * audio_clip = require_audio_clip (clip);
  if (audio_clip == nullptr)
    return false;

  const auto kind = AudioFunction::kind_from_id (
    utils::Utf8String::from_qstring (function_id).view ());
  if (!kind)
    {
      refuse_operation (QObject::tr ("Unknown function %1").arg (function_id));
      return false;
    }

  AudioFunction::Kind payload = *kind;
  const auto          applied = std::visit (
    [&options] (auto &k) {
      using K = std::decay_t<decltype (k)>;
      return apply_options (options, k, K::params ());
    },
    payload);
  if (!applied)
    {
      refuse_operation (applied.error ().to_qstring ());
      return false;
    }

  const auto range =
    (selection_start_tick >= 0.0 && selection_end_tick > selection_start_tick)
      ? std::optional<operations::ContentTickRange>{ operations::ContentTickRange{
          .start = dsp::ContentTick{ units::ticks (selection_start_tick) },
          .end = dsp::ContentTick{ units::ticks (selection_end_tick) },
        } }
      : std::nullopt;

  const auto report = operation_dispatcher_.invoke (
    operations::clip_add_audio_transform_operation (), audio_clip,
    std::move (payload), range);
  if (report.applied ())
    return true;
  report_operation_problem ("Applying audio function", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::moveAudioTransformEntry (
  structure::arrangement::Clip * clip,
  int                            from_index,
  int                            to_index)
{
  auto * audio_clip = require_audio_clip (clip);
  if (audio_clip == nullptr)
    return false;

  const auto report = operation_dispatcher_.invoke (
    operations::clip_move_audio_transform_operation (), audio_clip, from_index,
    to_index);
  if (report.applied ())
    return true;
  report_operation_problem ("Moving audio transform", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::removeAudioTransformEntry (
  structure::arrangement::Clip * clip,
  int                            index)
{
  auto * audio_clip = require_audio_clip (clip);
  if (audio_clip == nullptr)
    return false;

  const auto report = operation_dispatcher_.invoke (
    operations::clip_remove_audio_transform_operation (), audio_clip, index);
  if (report.applied ())
    return true;
  report_operation_problem ("Removing audio transform", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::setAudioTransformEntryEnabled (
  structure::arrangement::Clip * clip,
  int                            index,
  bool                           enabled)
{
  auto * audio_clip = require_audio_clip (clip);
  if (audio_clip == nullptr)
    return false;

  const auto report = operation_dispatcher_.invoke (
    operations::clip_set_audio_transform_enabled_operation (), audio_clip,
    index, enabled);
  if (report.applied ())
    return true;
  report_operation_problem ("Setting audio transform enabled state", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::bakeAudioClip (
  structure::arrangement::Clip * clip)
{
  auto * audio_clip = require_audio_clip (clip);
  if (audio_clip == nullptr)
    return false;

  const auto report = operation_dispatcher_.invoke (
    operations::clip_bake_audio_operation (), audio_clip);
  if (report.applied ())
    return true;
  report_operation_problem ("Baking audio clip", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::deleteObjects (
  QItemSelectionModel * selectionModel)
{
  // Extract selected objects from selection model
  auto selected_objects = extractSelectedObjects (selectionModel);
  if (selected_objects.empty ())
    {
      z_debug ("No objects selected to delete");
      return false;
    }

  // A reference whose object is gone names nothing to remove
  auto objects = live_objects (selected_objects);
  if (objects.empty ())
    {
      z_debug ("No objects selected to delete");
      return false;
    }
  const auto report = remove_objects (std::move (objects));
  if (report.applied ())
    return true;
  report_operation_problem ("Removing objects", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::deleteObject (
  structure::arrangement::ArrangerObject * object)
{
  if (object == nullptr)
    {
      z_warning ("No object given to delete");
      return false;
    }
  const auto report = remove_objects ({ object });
  if (report.applied ())
    return true;
  if (report.failed ())
    {
      report_operation_problem ("Removing objects", report);
      return false;
    }
  z_warning ("Removing objects was refused: {}", report.message);
  // One refusal is emitted per open macro; the others are logged only
  if (undo_stack_.macroActive () && delete_refusal_emitted_)
    return false;
  delete_refusal_emitted_ = true;
  Q_EMIT operationRefused (report_reason_of (report));
  return false;
}

operations::OperationReport
ArrangerObjectSelectionOperator::remove_objects (
  std::vector<structure::arrangement::ArrangerObject *> objects)
{
  return operation_dispatcher_.invoke (
    operations::arranger_remove_operation (), std::move (objects));
}

void
ArrangerObjectSelectionOperator::report_operation_problem (
  std::string_view                   what,
  const operations::OperationReport &report)
{
  if (report.failed ())
    z_error ("{} failed: {}", what, report.message);
  refuse_operation (report_reason_of (report));
}

bool
ArrangerObjectSelectionOperator::cutObjectsAt (
  QItemSelectionModel * selectionModel,
  double                ticks)
{
  auto selected_objects = extractSelectedObjects (selectionModel);
  auto objects = live_objects (selected_objects);
  if (objects.empty ())
    {
      z_debug ("No objects selected to cut");
      return false;
    }
  if (ticks < 0.0 || ticks > operations::kMaxTicks)
    {
      z_debug ("No cuttable objects at position {}", ticks);
      return false;
    }

  const dsp::TimelineTick cut_pos{ units::ticks (ticks) };
  auto                    targets =
    objects | std::views::filter ([cut_pos] (const auto * object) {
      return operations::detail::can_split_at (*object, cut_pos);
    })
    | std::ranges::to<std::vector> ();
  if (targets.empty ())
    {
      z_debug ("No cuttable objects at position {}", ticks);
      return false;
    }

  const auto report = operation_dispatcher_.invoke (
    operations::arranger_split_operation (), std::move (targets), cut_pos);
  if (report.applied ())
    return true;
  report_operation_problem ("Splitting objects", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::cutAllObjectsAt (
  double                         ticks,
  structure::arrangement::Clip * clip)
{
  if (ticks < 0.0 || ticks > operations::kMaxTicks)
    {
      z_debug ("No cuttable objects at position {}", ticks);
      return false;
    }

  const dsp::TimelineTick     cut_pos{ units::ticks (ticks) };
  operations::OperationReport report;
  if (clip != nullptr)
    {
      const auto target_clip =
        [clip] () -> std::optional<operations::SplittableClipParam::ValueType> {
        if (
          auto * midi_clip =
            qobject_cast<structure::arrangement::MidiClip *> (clip))
          {
            return midi_clip;
          }
        if (
          auto * chord_clip =
            qobject_cast<structure::arrangement::ChordClip *> (clip))
          {
            return chord_clip;
          }
        return std::nullopt;
      }();
      if (!target_clip.has_value ())
        {
          return false;
        }

      const auto cut_content = clip->contentWarp ()->timelineToContent (cut_pos);
      if (
        cut_content < dsp::ContentTick{}
        || cut_content > dsp::ContentTick{ units::ticks (operations::kMaxTicks) })
        {
          return false;
        }
      report = operation_dispatcher_.invoke (
        operations::clip_split_contents_operation (), *target_clip, cut_content);
    }
  else
    {
      report = operation_dispatcher_.invoke (
        operations::arranger_split_timeline_operation (), cut_pos);
    }

  if (report.applied ())
    {
      return report.result.contains ("splits")
             && !report.result["splits"].empty ();
    }
  report_operation_problem ("Splitting objects", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::cloneObjects (
  QItemSelectionModel * selectionModel)
{
  auto selected_objects = extractSelectedObjects (selectionModel);
  auto objects = live_objects (selected_objects);
  if (objects.empty ())
    {
      z_debug ("No objects selected to clone");
      return false;
    }

  const auto report = operation_dispatcher_.invoke (
    operations::arranger_duplicate_operation (), std::move (objects),
    units::ticks (0.0));
  if (report.applied ())
    return true;
  report_operation_problem ("Cloning objects", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::copyObjects (
  QItemSelectionModel * selectionModel)
{
  auto selected_objects = extractSelectedObjects (selectionModel);
  if (selected_objects.empty ())
    {
      z_debug ("No objects selected to copy");
      return false;
    }

  auto objects = copyable_objects (live_objects (selected_objects));
  if (objects.empty ())
    {
      z_warning ("No copyable objects selected");
      return false;
    }

  const auto report = operation_dispatcher_.invoke (
    operations::arranger_copy_operation (), std::move (objects));
  if (report.applied ())
    return true;
  report_operation_problem ("Copying objects", report);
  return false;
}

std::vector<structure::arrangement::ArrangerObject *>
ArrangerObjectSelectionOperator::copyable_objects (
  std::span<structure::arrangement::ArrangerObject * const> objects)
{
  std::vector<structure::arrangement::ArrangerObject *> copyable;
  copyable.reserve (objects.size ());
  for (auto * obj_ptr : objects)
    {
      auto obj_var = utils::convert_to_variant_qobj<
        structure::arrangement::ArrangerObjectPtrVariant> (obj_ptr);
      const bool copyable_object = std::visit (
        [] (const auto * obj) {
          return structure::arrangement::is_arranger_object_copyable (*obj);
        },
        obj_var);
      if (copyable_object)
        copyable.push_back (obj_ptr);
      else
        {
          z_warning (
            "Object {} cannot be copied and is skipped", obj_ptr->get_uuid ());
        }
    }
  return copyable;
}

bool
ArrangerObjectSelectionOperator::cutObjects (
  QItemSelectionModel * selectionModel)
{
  auto selected_objects = extractSelectedObjects (selectionModel);
  auto objects = live_objects (selected_objects);
  if (objects.empty ())
    {
      z_debug ("No objects selected to cut");
      return false;
    }

  const auto report = operation_dispatcher_.invoke (
    operations::arranger_cut_operation (), std::move (objects));
  if (report.applied ())
    return true;
  report_operation_problem ("Cutting objects", report);
  return false;
}

void
ArrangerObjectSelectionOperator::refuse_operation (const QString &reason)
{
  z_warning ("Refusing operation: {}", reason);
  Q_EMIT operationRefused (reason);
}

QVariantList
ArrangerObjectSelectionOperator::duplicateObjects (
  QItemSelectionModel * selectionModel)
{
  auto selected_objects = extractSelectedObjects (selectionModel);
  auto objects = live_objects (selected_objects);
  if (objects.empty ())
    {
      z_debug ("No objects selected to duplicate");
      return {};
    }

  const auto report = operation_dispatcher_.invoke (
    operations::arranger_duplicate_operation (), std::move (objects),
    std::nullopt);
  if (!report.applied ())
    {
      report_operation_problem ("Duplicating objects", report);
      return {};
    }

  return extract_uuid_list (report.result, "duplicates");
}

QVariantList
ArrangerObjectSelectionOperator::handle_paste_report (
  const operations::OperationReport &report)
{
  if (!report.applied ())
    {
      report_operation_problem ("Pasting objects", report);
      return {};
    }

  auto new_ids = extract_uuid_list (report.result, "objects");
  if (
    const auto it = report.result.find ("warnings");
    it != report.result.end () && it->is_array () && !it->empty ())
    {
      QStringList warnings;
      warnings.reserve (static_cast<qsizetype> (it->size ()));
      for (const auto &entry : *it)
        {
          if (entry.is_string ())
            {
              warnings.push_back (
                utils::Utf8String::from_utf8_encoded_string (
                  entry.get_ref<const std::string &> ())
                  .to_qstring ());
            }
        }
      if (!warnings.isEmpty ())
        {
          const auto summary = warnings.join (QStringLiteral ("\n"));
          z_warning (
            "Paste modified content: {}",
            utils::Utf8String::from_qstring (summary).view ());
          Q_EMIT pasteContentModified (summary);
        }
    }
  return new_ids;
}

QVariantList
ArrangerObjectSelectionOperator::pasteObjectsOnTimeline (
  structure::tracks::Track * targetTrack,
  double                     playheadTicks)
{
  if (!clipboard_.payload ().has_value ())
    {
      z_debug ("No clipboard payload to paste");
      return {};
    }

  const auto report = operation_dispatcher_.invoke (
    operations::arranger_paste_operation (),
    dsp::TimelineTick{ units::ticks (playheadTicks) },
    targetTrack != nullptr ? std::optional{ targetTrack } : std::nullopt,
    std::optional<structure::tracks::AutomationTrack *>{});
  return handle_paste_report (report);
}

QVariantList
ArrangerObjectSelectionOperator::pasteObjectsIntoClip (
  structure::arrangement::Clip * clip,
  double                         positionTicks)
{
  if (clip == nullptr)
    {
      z_warning ("No clip given to paste into");
      return {};
    }
  if (!clipboard_.payload ().has_value ())
    {
      z_debug ("No clipboard payload to paste");
      return {};
    }

  const auto target_clip =
    [clip] () -> std::optional<operations::PasteableClipParam::ValueType> {
    if (auto * midi = qobject_cast<structure::arrangement::MidiClip *> (clip))
      return midi;
    if (
      auto * automation =
        qobject_cast<structure::arrangement::AutomationClip *> (clip))
      return automation;
    if (auto * chord = qobject_cast<structure::arrangement::ChordClip *> (clip))
      return chord;
    return std::nullopt;
  }();
  if (!target_clip.has_value ())
    {
      refuse_operation (
        QObject::tr ("The clipboard objects could not be pasted here"));
      return {};
    }

  const auto report = operation_dispatcher_.invoke (
    operations::clip_paste_contents_operation (), *target_clip,
    dsp::ContentTick{ units::ticks (positionTicks) });
  return handle_paste_report (report);
}

bool
ArrangerObjectSelectionOperator::toggleMute (
  QItemSelectionModel * selectionModel)
{
  auto selected_objects = extractSelectedObjects (selectionModel);
  if (selected_objects.empty ())
    {
      z_debug ("No objects selected for mute toggle");
      return false;
    }

  auto targets =
    live_objects (selected_objects) | std::views::filter ([] (const auto * obj) {
      return obj->mute () != nullptr;
    })
    | std::ranges::to<std::vector> ();
  if (targets.empty ())
    {
      z_debug ("No muteable objects selected");
      return false;
    }

  const bool new_muted = !targets.front ()->mute ()->muted ();
  const auto report =
    new_muted
      ? operation_dispatcher_.invoke (
          operations::arranger_mute_operation (), std::move (targets))
      : operation_dispatcher_.invoke (
          operations::arranger_unmute_operation (), std::move (targets));
  if (report.applied ())
    return true;
  log_edit_problem (new_muted ? "Muting objects" : "Unmuting objects", report);
  return false;
}

namespace
{
/**
 * @brief The objects of @p objects as pointers to @p ObjectT, or
 * std::nullopt when one of them is of another type.
 */
template <typename ObjectT>
std::optional<std::vector<ObjectT *>>
objects_of_kind (
  std::span<structure::arrangement::ArrangerObject * const> objects)
{
  std::vector<ObjectT *> typed;
  typed.reserve (objects.size ());
  for (auto * object : objects)
    {
      auto * cast = qobject_cast<ObjectT *> (object);
      if (cast == nullptr)
        {
          return std::nullopt;
        }
      typed.push_back (cast);
    }
  return typed;
}

std::vector<structure::arrangement::ArrangerObject *>
colorable_objects_of (const auto &object_refs)
{
  std::vector<structure::arrangement::ArrangerObject *> colorable;
  for (const auto &obj_ref : object_refs)
    {
      if (obj_ref.get ()->color () != nullptr)
        {
          colorable.push_back (obj_ref.get ());
        }
    }
  return colorable;
}

/** The edge @p direction moves, as the clip operations name it. */
operations::ResizeEdge
fade_edge_of (commands::ResizeDirection direction)
{
  return direction == commands::ResizeDirection::FromStart
           ? operations::ResizeEdge::Start
           : operations::ResizeEdge::End;
}
}

bool
ArrangerObjectSelectionOperator::setColor (
  QItemSelectionModel * selectionModel,
  const QColor         &color)
{
  if (!color.isValid ())
    {
      z_warning ("Refusing to set an invalid object color");
      return false;
    }

  auto selected_objects = extractSelectedObjects (selectionModel);
  auto clips =
    live_objects (selected_objects)
    | utils::views::qobject_cast_and_filter<structure::arrangement::Clip>
    | std::ranges::to<std::vector> ();
  if (clips.empty ())
    {
      z_debug ("No colorable objects selected for color change");
      return false;
    }

  const auto report = operation_dispatcher_.invoke (
    operations::clip_set_color_operation (), std::move (clips),
    utils::Color (color));
  if (report.applied ())
    return true;
  log_edit_problem ("Setting clip color", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::unsetColor (
  QItemSelectionModel * selectionModel)
{
  auto selected_objects = extractSelectedObjects (selectionModel);
  auto clips =
    live_objects (selected_objects)
    | utils::views::qobject_cast_and_filter<structure::arrangement::Clip>
    | std::ranges::to<std::vector> ();
  if (clips.empty ())
    {
      z_debug ("No colorable objects selected for color reset");
      return false;
    }

  const auto report = operation_dispatcher_.invoke (
    operations::clip_unset_color_operation (), std::move (clips));
  if (report.applied ())
    return true;
  log_edit_problem ("Resetting clip color", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::selectionHasColorableObjects (
  QItemSelectionModel * selectionModel)
{
  return firstSelectedColorableObject (selectionModel) != nullptr;
}

structure::arrangement::ArrangerObject *
ArrangerObjectSelectionOperator::firstSelectedColorableObject (
  QItemSelectionModel * selectionModel)
{
  auto       selected_objects = extractSelectedObjects (selectionModel);
  const auto colorable = colorable_objects_of (selected_objects);
  return colorable.empty () ? nullptr : colorable.front ();
}

structure::tracks::Track *
ArrangerObjectSelectionOperator::firstSelectedColorableObjectTrack (
  QItemSelectionModel * selectionModel)
{
  auto * obj = firstSelectedColorableObject (selectionModel);
  return obj != nullptr ? track_for_object_provider_ (obj) : nullptr;
}

bool
ArrangerObjectSelectionOperator::setStretchAlgorithm (
  QItemSelectionModel *          selectionModel,
  dsp::StretchOptions::Algorithm algorithm)
{
  auto selected_objects = extractSelectedObjects (selectionModel);
  if (selected_objects.empty ())
    {
      z_debug ("No objects selected for algorithm change");
      return false;
    }

  auto targets =
    live_objects (selected_objects)
    | utils::views::qobject_cast_and_filter<structure::arrangement::AudioClip>
    | std::ranges::to<std::vector> ();
  if (targets.empty ())
    {
      z_debug ("No audio clips selected");
      return false;
    }

  const auto report = operation_dispatcher_.invoke (
    operations::clip_set_timestretch_mode_operation (), std::move (targets),
    algorithm);
  if (report.applied ())
    return true;
  log_edit_problem ("Setting timestretch mode", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::setTimebaseOverride (
  QItemSelectionModel * selectionModel,
  dsp::Timebase         timebase)
{
  auto selected_objects = extractSelectedObjects (selectionModel);
  auto clips =
    live_objects (selected_objects)
    | utils::views::qobject_cast_and_filter<structure::arrangement::Clip>
    | std::ranges::to<std::vector> ();
  if (clips.empty ())
    {
      z_debug ("No clips selected for timebase override");
      return false;
    }

  const auto report = operation_dispatcher_.invoke (
    operations::clip_set_timebase_operation (), std::move (clips), timebase);
  if (report.applied ())
    return true;
  log_edit_problem ("Setting clip timebase", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::clearTimebaseOverride (
  QItemSelectionModel * selectionModel)
{
  auto selected_objects = extractSelectedObjects (selectionModel);
  auto clips =
    live_objects (selected_objects)
    | utils::views::qobject_cast_and_filter<structure::arrangement::Clip>
    | std::ranges::to<std::vector> ();
  if (clips.empty ())
    {
      z_debug ("No clips selected for timebase clear");
      return false;
    }

  const auto report = operation_dispatcher_.invoke (
    operations::clip_clear_timebase_operation (), std::move (clips));
  if (report.applied ())
    return true;
  log_edit_problem ("Clearing clip timebase", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::setScale (
  structure::arrangement::ScaleObject * scaleObject,
  dsp::MusicalNote                      rootKey,
  dsp::MusicalScale::ScaleType          scaleType)
{
  if (scaleObject == nullptr)
    {
      z_warning ("Refusing to edit the scale of a null scale object");
      return false;
    }
  const auto *                                scale = scaleObject->scale ();
  std::optional<undo::UndoStack::ScopedMacro> macro;
  if (
    scale != nullptr && scale->rootKey () != rootKey
    && scale->scaleType () != scaleType)
    {
      macro.emplace (undo_stack_, QObject::tr ("Edit Scale"));
    }
  const auto root_key_report = operation_dispatcher_.invoke (
    operations::scale_set_root_key_operation (), scaleObject, rootKey);
  const auto type_report = operation_dispatcher_.invoke (
    operations::scale_set_scale_type_operation (), scaleObject, scaleType);
  log_edit_problem ("Editing scale", root_key_report);
  log_edit_problem ("Editing scale", type_report);
  return root_key_report.applied () && type_report.applied ();
}

bool
ArrangerObjectSelectionOperator::setFadeCurve (
  structure::arrangement::AudioClip * clip,
  commands::ResizeDirection           edge,
  dsp::CurveOptions::Algorithm        algorithm,
  double                              curviness)
{
  if (clip == nullptr)
    {
      z_warning ("Refusing to set the fade curve of a null clip");
      return false;
    }

  const auto report = operation_dispatcher_.invoke (
    operations::clip_set_fade_curve_operation (), std::vector{ clip },
    fade_edge_of (edge), std::optional{ algorithm }, std::optional{ curviness });
  if (report.applied ())
    return true;
  log_edit_problem ("Setting the fade curve", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::resizeFade (
  structure::arrangement::AudioClip * clip,
  commands::ResizeDirection           edge,
  double                              delta)
{
  if (clip == nullptr)
    {
      z_warning ("Refusing to resize the fade of a null clip");
      return false;
    }
  if (utils::math::floats_equal (delta, 0.0))
    {
      // No resize needed
      return true;
    }

  const auto report = operation_dispatcher_.invoke (
    operations::clip_resize_fade_operation (), std::vector{ clip },
    fade_edge_of (edge), units::ticks (delta));
  if (report.applied ())
    return true;
  log_edit_problem ("Resizing fade", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::setAutomationCurve (
  structure::arrangement::AutomationPoint * point,
  dsp::CurveOptions::Algorithm              algorithm,
  double                                    curviness)
{
  if (point == nullptr)
    {
      z_warning ("Refusing to set the curve of a null automation point");
      return false;
    }

  const auto report = operation_dispatcher_.invoke (
    operations::automation_set_curve_operation (), std::vector{ point },
    std::optional{ algorithm }, std::optional{ curviness });
  if (report.applied ())
    return true;
  log_edit_problem ("Setting the automation curve", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::selectionHasTimebaseProviders (
  QItemSelectionModel * selectionModel)
{
  auto selected_objects = extractSelectedObjects (selectionModel);
  return std::ranges::any_of (selected_objects, [] (const auto &obj_ref) {
    auto obj_var = utils::convert_to_variant_qobj<
      structure::arrangement::ArrangerObjectPtrVariant> (obj_ref.get ());
    return std::visit (
      [] (const auto &obj) {
        using ObjectT = utils::base_type<decltype (obj)>;
        return structure::arrangement::ClipObject<ObjectT>;
      },
      obj_var);
  });
}

bool
ArrangerObjectSelectionOperator::moveAutomationPointsByDelta (
  QItemSelectionModel * selectionModel,
  double                delta)
{
  if (utils::math::floats_equal (delta, 0.0))
    {
      // No movement needed
      return true;
    }

  // Extract selected objects from selection model
  auto selected_objects = extractSelectedObjects (selectionModel);
  if (selected_objects.empty ())
    {
      z_warning ("No objects selected for movement");
      return false;
    }

  std::vector<structure::arrangement::AutomationPoint *> points;
  for (const auto &obj_ref : selected_objects)
    {
      auto * point =
        obj_ref.get_object_as<structure::arrangement::AutomationPoint> ();
      if (point == nullptr)
        {
          z_warning (
            "The selection holds an object that is no automation point");
          return false;
        }
      points.push_back (point);
    }

  const auto report = operation_dispatcher_.invoke (
    operations::automation_shift_values_operation (), std::move (points), delta);
  if (report.applied ())
    return true;
  log_edit_problem ("Moving objects", report);
  return false;
}

bool
ArrangerObjectSelectionOperator::resizeObjects (
  QItemSelectionModel *     selectionModel,
  commands::ResizeType      type,
  commands::ResizeDirection direction,
  double                    delta)
{
  if (utils::math::floats_equal (delta, 0.0))
    {
      // No resize needed
      return true;
    }

  // Extract selected objects from selection model
  auto selected_objects = extractSelectedObjects (selectionModel);
  auto objects = live_objects (selected_objects);
  if (objects.empty ())
    {
      z_warning ("No objects selected for resize");
      return false;
    }

  // A positive number of ticks makes the object longer. The given
  // delta is the distance the edge moves, to the right when positive;
  // a fade gets longer when it is positive.
  const bool from_start = direction == commands::ResizeDirection::FromStart;
  const auto edge =
    from_start ? operations::ResizeEdge::Start : operations::ResizeEdge::End;
  const auto ticks = units::ticks (
    (from_start && type != commands::ResizeType::Fades) ? -delta : delta);

  operations::OperationReport report;
  switch (type)
    {
    case commands::ResizeType::Bounds:
      report = operation_dispatcher_.invoke (
        operations::arranger_resize_operation (), std::move (objects), edge,
        ticks);
      break;
    case commands::ResizeType::LoopPoints:
      {
        auto clips = objects_of_kind<structure::arrangement::Clip> (objects);
        if (!clips.has_value ())
          {
            z_warning ("The selection holds an object that is not a clip");
            return false;
          }
        report = operation_dispatcher_.invoke (
          operations::clip_resize_loop_operation (), std::move (*clips), edge,
          ticks);
        break;
      }
    case commands::ResizeType::Fades:
      {
        auto clips =
          objects_of_kind<structure::arrangement::AudioClip> (objects);
        if (!clips.has_value ())
          {
            z_warning (
              "The selection holds an object that is not an audio clip");
            return false;
          }
        report = operation_dispatcher_.invoke (
          operations::clip_resize_fade_operation (), std::move (*clips), edge,
          ticks);
        break;
      }
    }
  if (report.applied ())
    return true;
  log_edit_problem ("Resizing objects", report);
  return false;
}

auto
ArrangerObjectSelectionOperator::extractSelectedObjects (
  const QItemSelectionModel * selectionModel) -> SelectedObjectsVector
{
  SelectedObjectsVector objects;

  if (selectionModel == nullptr)
    {
      z_debug ("No selection model given; selection is empty");
      return objects;
    }
  const auto selected_indexes = selectionModel->selectedIndexes ();
  for (const auto &index : selected_indexes)
    {
      // Get the object from the model index
      auto variant = index.data (
        structure::arrangement::ArrangerObjectListModel::
          ArrangerObjectUuidReferenceRole);
      if (
        variant
          .canConvert<structure::arrangement::ArrangerObjectUuidReference *> ())
        {
          auto * obj_ref = variant.value<
            structure::arrangement::ArrangerObjectUuidReference *> ();
          objects.push_back (*obj_ref);
        }
    }

  return objects;
}

std::vector<structure::arrangement::ArrangerObject *>
ArrangerObjectSelectionOperator::live_objects (
  const SelectedObjectsVector &objects)
{
  return objects | std::views::transform ([] (const auto &obj_ref) {
           return obj_ref.get ();
         })
         | utils::views::filter_null | std::ranges::to<std::vector> ();
}

void
ArrangerObjectSelectionOperator::log_edit_problem (
  std::string_view                   what,
  const operations::OperationReport &report)
{
  if (report.failed ())
    z_error ("{} failed: {}", what, report.message);
  else
    z_warning ("{} was refused: {}", what, report.message);
}

} // namespace zrythm::actions
