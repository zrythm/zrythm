// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "utils/format_qt.h"

#include "actions/arranger_object_selection_operator.h"
#include "commands/add_arranger_object_command.h"
#include "commands/arranger_object_owner_ref.h"
#include "commands/bake_audio_clip_command.h"
#include "commands/change_arranger_object_color_command.h"
#include "commands/change_timebase_override_command.h"
#include "commands/change_uuid_identifiable_object_property_command.h"
#include "commands/move_arranger_objects_command.h"
#include "commands/resize_arranger_objects_command.h"
#include "commands/set_audio_clip_transforms_command.h"
#include "commands/transform_arranger_objects_command.h"
#include "dsp/content_time_warp.h"
#include "dsp/tick_types.h"
#include "dsp/timebase.h"
#include "dsp/timestretch_engine.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/audio_clip.h"
#include "structure/arrangement/audio_function.h"
#include "structure/arrangement/audio_source_object.h"
#include "structure/arrangement/automation_function.h"
#include "structure/arrangement/midi_function.h"
#include "utils/exceptions.h"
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
  undo::UndoStack                               &undoStack,
  operations::OperationDispatcher               &operation_dispatcher,
  ObjectOwnerProvider                            objectOwnerProvider,
  TrackForObjectProvider                         trackForObjectProvider,
  structure::arrangement::ArrangerObjectFactory &objectFactory,
  structure::project::ProjectRegistry           &projectRegistry,
  services::Clipboard                           &clipboard,
  QObject *                                      parent)
    : QObject (parent), undo_stack_ (undoStack),
      operation_dispatcher_ (operation_dispatcher),
      object_owner_provider_ (std::move (objectOwnerProvider)),
      track_for_object_provider_ (std::move (trackForObjectProvider)),
      object_factory_ (objectFactory), project_registry_ (projectRegistry),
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

  // Extract selected objects from selection model
  auto selected_objects = extractSelectedObjects (selectionModel);
  if (selected_objects.empty ())
    {
      z_debug ("No objects selected for velocity change");
      return false;
    }

  // Per-note clamping is applied in MoveArrangerObjectsCommand::redo, so push
  // the raw delta. Skip only when no selected note would actually change, to
  // avoid pushing no-op undo entries (e.g. all notes already pinned at a bound
  // and the delta pushes further into it).
  const bool any_change = std::ranges::any_of (
    selected_objects, [velocity_delta] (const auto &obj_ref) {
      auto * note =
        obj_ref.template get_object_as<structure::arrangement::MidiNote> ();
      return note
             && std::clamp (note->velocity () + velocity_delta, 0, 127)
                  != note->velocity ();
    });
  if (!any_change)
    {
      return true;
    }

  // Create and push command
  auto command = std::make_unique<commands::MoveArrangerObjectsCommand> (
    std::move (selected_objects), units::ticks (0),
    static_cast<double> (velocity_delta),
    commands::MoveArrangerObjectsCommand::VerticalChangeType::Velocity);
  undo_stack_.push (std::move (command));

  return true;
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

  std::vector<structure::arrangement::MidiNote *> target_notes;
  for (const auto &obj_ref : extractSelectedObjects (selectionModel))
    {
      if (
        auto * note =
          obj_ref.template get_object_as<structure::arrangement::MidiNote> ();
        note != nullptr)
        {
          target_notes.push_back (note);
        }
    }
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

  // Velocity of the ramp line at the given timeline position, clamped to
  // the nearest endpoint outside the line's span
  const auto velocity_at = [=] (double ticks) {
    const double t =
      (end_ticks == start_ticks)
        ? 1.0
        : std::clamp ((ticks - start_ticks) / (end_ticks - start_ticks), 0.0, 1.0);
    return std::clamp (
      static_cast<int> (
        std::lround (start_value + t * (end_value - start_value))),
      0, 127);
  };

  undo::UndoStack::ScopedMacro macro (
    undo_stack_, QObject::tr ("Ramp Velocities"));
  for (auto * note : target_notes)
    {
      const int new_velocity = velocity_at (
        structure::arrangement::timeline_ticks (*note).asDouble ());
      if (new_velocity == note->velocity ())
        continue;
      undo_stack_.push (
        std::make_unique<commands::ChangeUuidIdentifiableObjectPropertyCommand> (
          *note, object_factory_.registry (), QStringLiteral ("velocity"),
          new_velocity, commands::Command::EngineRequirement::None));
    }

  return true;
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

  std::vector<structure::arrangement::ArrangerObjectUuidReference> objects;
  std::vector<MidiNote *>                                          notes;
  for (const auto &obj_ref : extractSelectedObjects (selectionModel))
    {
      if (
        auto * note = obj_ref.template get_object_as<MidiNote> ();
        note != nullptr)
        {
          objects.push_back (obj_ref);
          notes.push_back (note);
        }
    }
  if (notes.empty ())
    {
      refuse_operation (QObject::tr ("No MIDI notes selected"));
      return false;
    }

  // Fill the kind's parameters from the options, refusing unknown keys
  // and values outside the declared ranges
  const auto result = std::visit (
    [&] (const auto &kind_instance) -> std::optional<MidiFunction::Result> {
      using K = std::decay_t<decltype (kind_instance)>;
      auto       params = kind_instance;
      const auto applied =
        structure::arrangement::apply_options (options, params, K::params ());
      if (!applied)
        {
          refuse_operation (applied.error ().to_qstring ());
          return std::nullopt;
        }
      return K::compute (notes, params);
    },
    *kind);
  if (!result)
    return false;

  const auto to_command_state = [] (const MidiFunction::NoteState &state) {
    commands::TransformableObjectState command_state;
    command_state.position_ticks_ = state.position_ticks_;
    command_state.length_ticks_ = state.length_ticks_;
    command_state.pitch_ = state.pitch_;
    command_state.velocity_ = state.velocity_;
    return command_state;
  };
  const auto current_state = [] (const MidiNote &note) {
    commands::TransformableObjectState state;
    state.position_ticks_ = note.position ()->asTick ();
    state.length_ticks_ = note.length ()->asTick ();
    state.pitch_ = note.pitch ();
    state.velocity_ = note.velocity ();
    return state;
  };

  // Skip notes the function leaves unchanged, so that no-op functions push
  // nothing
  std::vector<structure::arrangement::ArrangerObjectUuidReference>
                                                  changed_objects;
  std::vector<commands::TransformableObjectState> changed_states;
  for (
    const auto &[obj_ref, note, state] :
    std::views::zip (objects, notes, result->new_states_))
    {
      const auto after = to_command_state (state);
      if (after == current_state (*note))
        continue;
      changed_objects.push_back (obj_ref);
      changed_states.push_back (after);
    }
  if (changed_objects.empty () && result->added_notes_.empty ())
    {
      return true;
    }

  const QString text =
    QObject::tr ("Apply %1")
      .arg (MidiFunction::label (*kind, true).to_qstring ());

  // Construct all commands before pushing any: a failing clone refuses the
  // whole operation instead of leaving a half-applied macro
  std::vector<std::unique_ptr<commands::Command>> add_commands;
  for (const auto &added : result->added_notes_)
    {
      auto clone = clone_and_attach (
        utils::convert_to_variant_qobj<
          structure::arrangement::ArrangerObjectPtrVariant> (
          objects[added.source_index_].get ()),
        [&state = added.state_] (structure::arrangement::ArrangerObject &object) {
          auto * note =
            qobject_cast<structure::arrangement::MidiNote *> (&object);
          note->setPitch (state.pitch_);
          note->setVelocity (state.velocity_);
          note->position ()->set_ticks (state.position_ticks_);
          note->length ()->set_ticks (state.length_ticks_);
        });
      if (!clone)
        {
          refuse_operation (
            QObject::tr ("Cannot add the notes the function requires"));
          return false;
        }
      add_commands.push_back (std::move (clone->command));
    }

  undo::UndoStack::ScopedMacro macro (undo_stack_, text);
  if (!changed_objects.empty ())
    {
      undo_stack_.push (
        std::make_unique<commands::TransformArrangerObjectsCommand> (
          std::move (changed_objects), std::move (changed_states), text));
    }
  for (auto &command : add_commands)
    {
      undo_stack_.push (std::move (command));
    }

  return true;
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

  std::vector<structure::arrangement::ArrangerObjectUuidReference> objects;
  std::vector<AutomationPoint *>                                   points;
  for (const auto &obj_ref : extractSelectedObjects (selectionModel))
    {
      if (
        auto * point = obj_ref.template get_object_as<AutomationPoint> ();
        point != nullptr)
        {
          objects.push_back (obj_ref);
          points.push_back (point);
        }
    }
  if (points.empty ())
    {
      refuse_operation (QObject::tr ("No automation points selected"));
      return false;
    }

  const auto result = AutomationFunction::compute (points, *kind);

  const auto to_command_state = [] (const AutomationFunction::PointState &st) {
    commands::TransformableObjectState command_state;
    command_state.position_ticks_ = st.position_ticks_;
    command_state.automation_value_ = st.value_;
    command_state.curve_algorithm_ = st.curve_algorithm_;
    command_state.curve_curviness_ = st.curve_curviness_;
    return command_state;
  };
  const auto current_state = [] (const AutomationPoint &point) {
    commands::TransformableObjectState state;
    state.position_ticks_ = point.position ()->asTick ();
    state.automation_value_ = point.value ();
    state.curve_algorithm_ = point.curveOpts ()->algorithm ();
    state.curve_curviness_ = point.curveOpts ()->curviness ();
    return state;
  };

  // Skip points the function leaves unchanged, so that no-op functions push
  // nothing
  std::vector<structure::arrangement::ArrangerObjectUuidReference>
                                                  changed_objects;
  std::vector<commands::TransformableObjectState> changed_states;
  for (
    const auto &[obj_ref, point, state] :
    std::views::zip (objects, points, result.new_states_))
    {
      const auto after = to_command_state (state);
      if (after == current_state (*point))
        continue;
      changed_objects.push_back (obj_ref);
      changed_states.push_back (after);
    }
  if (changed_objects.empty ())
    {
      return true;
    }

  const QString text =
    QObject::tr ("Apply %1")
      .arg (AutomationFunction::label (*kind, true).to_qstring ());

  undo_stack_.push (
    std::make_unique<commands::TransformArrangerObjectsCommand> (
      std::move (changed_objects), std::move (changed_states), text));

  return true;
}

bool
ArrangerObjectSelectionOperator::applyAudioFunction (
  structure::arrangement::Clip * clip,
  double                         selection_start_tick,
  double                         selection_end_tick,
  const QString                 &function_id,
  const QVariantMap             &options)
{
  using structure::arrangement::AudioClip;
  using structure::arrangement::AudioSourceObject;
  namespace AudioFunction = structure::arrangement::AudioFunction;

  auto * audio_clip = qobject_cast<AudioClip *> (clip);
  if (audio_clip == nullptr)
    {
      refuse_operation (QObject::tr ("The clip is not an audio clip"));
      return false;
    }

  if (
    audio_clip
      ->structure::arrangement::ArrangerObjectOwner<
        AudioSourceObject>::get_children_view ()
      .empty ())
    {
      refuse_operation (QObject::tr ("The clip has no audio"));
      return false;
    }

  const auto kind = AudioFunction::kind_from_id (
    utils::Utf8String::from_qstring (function_id).view ());
  if (!kind)
    {
      refuse_operation (QObject::tr ("Unknown function %1").arg (function_id));
      return false;
    }

  // Fades need a selected range; the other functions default to the
  // clip's audible span
  const bool has_selection =
    selection_start_tick >= 0.0 && selection_end_tick > selection_start_tick;
  if (
    !has_selection
    && (std::holds_alternative<AudioFunction::FadeIn> (*kind) || std::holds_alternative<AudioFunction::FadeOut> (*kind)))
    {
      refuse_operation (
        QObject::tr ("%1 needs a selected range")
          .arg (AudioFunction::label (*kind, true).to_qstring ()));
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

  const auto range_start =
    has_selection
      ? dsp::ContentTick{ units::ticks (selection_start_tick) }
      : audio_clip->clipStartPosition ()->asTick ();
  const auto range_end =
    has_selection
      ? dsp::ContentTick{ units::ticks (selection_end_tick) }
      : (audio_clip->looped ()
           ? audio_clip->loopEndPosition ()->asTick ()
           : audio_clip->clipStartPosition ()->asTick ()
               + audio_clip->length ()->asTick ());
  std::visit (
    [&] (auto &k) {
      using K = std::decay_t<decltype (k)>;
      if constexpr (
        std::same_as<K, AudioFunction::NormalizePeak>
        || std::same_as<K, AudioFunction::NormalizeRms>)
        {
          k.gain = AudioFunction::normalize_gain (
            *audio_clip, range_start, range_end,
            std::same_as<K, AudioFunction::NormalizeRms>);
        }
    },
    payload);

  AudioFunction::Entry entry{
    .start = range_start, .end = range_end, .kind = std::move (payload)
  };

  auto after_entries =
    audio_clip->transform_entries () | std::ranges::to<std::vector> ();
  after_entries.push_back (entry);

  const QString text =
    QObject::tr ("Apply %1")
      .arg (AudioFunction::label (entry, true).to_qstring ());

  undo_stack_.push (
    std::make_unique<commands::SetAudioClipTransformsCommand> (
      structure::arrangement::ArrangerObjectUuidReference (
        audio_clip->get_uuid (), project_registry_),
      std::move (after_entries), text));

  return true;
}

structure::arrangement::AudioClip *
ArrangerObjectSelectionOperator::audio_clip_for_transform_entries (
  structure::arrangement::Clip * clip)
{
  auto * audio_clip = qobject_cast<structure::arrangement::AudioClip *> (clip);
  if (audio_clip == nullptr)
    {
      refuse_operation (QObject::tr ("The clip is not an audio clip"));
      return nullptr;
    }
  return audio_clip;
}

void
ArrangerObjectSelectionOperator::push_transform_entries (
  structure::arrangement::AudioClip                        &audio_clip,
  std::vector<structure::arrangement::AudioFunction::Entry> entries,
  const QString                                            &text)
{
  undo_stack_.push (
    std::make_unique<commands::SetAudioClipTransformsCommand> (
      structure::arrangement::ArrangerObjectUuidReference (
        audio_clip.get_uuid (), project_registry_),
      std::move (entries), text));
}

bool
ArrangerObjectSelectionOperator::moveAudioTransformEntry (
  structure::arrangement::Clip * clip,
  int                            from_index,
  int                            to_index)
{
  auto * audio_clip = audio_clip_for_transform_entries (clip);
  if (audio_clip == nullptr)
    return false;

  auto entries =
    audio_clip->transform_entries () | std::ranges::to<std::vector> ();
  if (
    from_index < 0 || from_index >= static_cast<int> (entries.size ())
    || to_index < 0 || to_index >= static_cast<int> (entries.size ()))
    {
      refuse_operation (
        QObject::tr ("Invalid transform entry index %1 → %2")
          .arg (from_index)
          .arg (to_index));
      return false;
    }
  if (from_index == to_index)
    return true;

  auto entry = std::move (entries[from_index]);
  entries.erase (entries.begin () + from_index);
  entries.insert (entries.begin () + to_index, std::move (entry));

  push_transform_entries (
    *audio_clip, std::move (entries), QObject::tr ("Reorder Transform Entries"));

  return true;
}

bool
ArrangerObjectSelectionOperator::removeAudioTransformEntry (
  structure::arrangement::Clip * clip,
  int                            index)
{
  namespace AudioFunction = structure::arrangement::AudioFunction;
  auto * audio_clip = audio_clip_for_transform_entries (clip);
  if (audio_clip == nullptr)
    return false;

  auto entries =
    audio_clip->transform_entries () | std::ranges::to<std::vector> ();
  if (index < 0 || index >= static_cast<int> (entries.size ()))
    {
      refuse_operation (
        QObject::tr ("Invalid transform entry index %1").arg (index));
      return false;
    }
  const auto text =
    QObject::tr ("Remove %1")
      .arg (AudioFunction::label (entries[index], true).to_qstring ());
  entries.erase (entries.begin () + index);

  push_transform_entries (*audio_clip, std::move (entries), text);

  return true;
}

bool
ArrangerObjectSelectionOperator::setAudioTransformEntryEnabled (
  structure::arrangement::Clip * clip,
  int                            index,
  bool                           enabled)
{
  namespace AudioFunction = structure::arrangement::AudioFunction;
  auto * audio_clip = audio_clip_for_transform_entries (clip);
  if (audio_clip == nullptr)
    return false;

  auto entries =
    audio_clip->transform_entries () | std::ranges::to<std::vector> ();
  if (index < 0 || index >= static_cast<int> (entries.size ()))
    {
      refuse_operation (
        QObject::tr ("Invalid transform entry index %1").arg (index));
      return false;
    }
  if (entries[index].enabled == enabled)
    return true;

  const auto text =
    (enabled ? QObject::tr ("Enable %1") : QObject::tr ("Bypass %1"))
      .arg (AudioFunction::label (entries[index], true).to_qstring ());
  entries[index].enabled = enabled;

  push_transform_entries (*audio_clip, std::move (entries), text);

  return true;
}

bool
ArrangerObjectSelectionOperator::bakeAudioClip (
  structure::arrangement::Clip * clip)
{
  namespace AudioFunction = structure::arrangement::AudioFunction;
  using structure::arrangement::AudioSourceObject;
  auto * audio_clip = audio_clip_for_transform_entries (clip);
  if (audio_clip == nullptr)
    return false;

  if (
    audio_clip
      ->structure::arrangement::ArrangerObjectOwner<
        AudioSourceObject>::get_children_view ()
      .empty ())
    {
      refuse_operation (QObject::tr ("The clip has no audio"));
      return false;
    }
  if (audio_clip->transform_entries ().empty ())
    {
      refuse_operation (QObject::tr ("The clip has no transform entries"));
      return false;
    }
  const auto has_enabled_entry = std::ranges::any_of (
    audio_clip->transform_entries (),
    [] (const AudioFunction::Entry &entry) { return entry.enabled; });
  if (!has_enabled_entry)
    {
      refuse_operation (
        QObject::tr ("The clip has no enabled transform entries"));
      return false;
    }
  const auto baked_ref =
    AudioFunction::bake_audio_clip (*audio_clip, project_registry_);
  if (!baked_ref.has_value ())
    {
      refuse_operation (QObject::tr ("Baking failed"));
      return false;
    }

  undo_stack_.push (
    std::make_unique<commands::BakeAudioClipCommand> (
      structure::arrangement::ArrangerObjectUuidReference (
        audio_clip->get_uuid (), project_registry_),
      baked_ref, QObject::tr ("Bake Transform Entries")));

  return true;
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
  if (!(ticks >= 0.0 && ticks <= operations::kMaxTicks))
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
  if (!(ticks >= 0.0 && ticks <= operations::kMaxTicks))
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
        !(cut_content >= dsp::ContentTick{}
          && cut_content
               <= dsp::ContentTick{ units::ticks (operations::kMaxTicks) }))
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

std::optional<ArrangerObjectSelectionOperator::CloneAndAttachResult>
ArrangerObjectSelectionOperator::clone_and_attach (
  structure::arrangement::ArrangerObjectPtrVariant                      obj_var,
  const std::function<void (structure::arrangement::ArrangerObject &)> &mutate)
{
  auto new_obj_ref = std::visit (
    [&] (const auto * obj) -> structure::arrangement::ArrangerObjectUuidReference {
      return object_factory_.clone_new_object_identity (*obj);
    },
    obj_var);

  if (mutate)
    mutate (*new_obj_ref.get ());

  auto owner_var = object_owner_provider_ (obj_var);
  return std::visit (
    [&] (auto &owner) -> std::optional<CloneAndAttachResult> {
      if (owner == nullptr)
        {
          z_warning (
            "No owner found for object {}",
            std::visit (
              [] (const auto * obj) { return obj->get_uuid (); }, obj_var));
          // The clone stays unowned: it is destroyed automatically once
          // its last reference (new_obj_ref here) goes away
          return std::nullopt;
        }
      return std::visit (
        [&] (auto * obj) -> CloneAndAttachResult {
          using ObjectT = utils::base_type<decltype (obj)>;
          return CloneAndAttachResult{
            std::make_unique<commands::AddArrangerObjectCommand<ObjectT>> (
              commands::to_owner_ref (owner_var, project_registry_), new_obj_ref),
            type_safe::get (new_obj_ref.id ())
          };
        },
        obj_var);
    },
    owner_var);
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

  struct MuteTarget
  {
    structure::arrangement::ArrangerObject * owner_obj;
    QObject *                                mute_obj;
    bool                                     current_muted;
  };

  std::vector<MuteTarget> targets;
  for (const auto &obj_ref : selected_objects)
    {
      auto * mute = obj_ref.get ()->mute ();
      if (mute != nullptr)
        {
          targets.push_back ({ obj_ref.get (), mute, mute->muted () });
        }
    }

  if (targets.empty ())
    {
      z_debug ("No muteable objects selected");
      return false;
    }

  const bool new_muted = !targets.front ().current_muted;

  undo::UndoStack::ScopedMacro macro (
    undo_stack_,
    new_muted
      ? QObject::tr ("Mute %1 Objects").arg (targets.size ())
      : QObject::tr ("Unmute %1 Objects").arg (targets.size ()));
  for (const auto &target : targets)
    {
      undo_stack_.push (
        std::make_unique<commands::ChangeUuidIdentifiableObjectPropertyCommand> (
          *target.owner_obj, *target.mute_obj, object_factory_.registry (),
          QStringLiteral ("muted"), new_muted,
          commands::Command::EngineRequirement::None));
    }

  return true;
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

  auto       selected_objects = extractSelectedObjects (selectionModel);
  const auto colorable = colorable_objects_of (selected_objects);
  if (colorable.empty ())
    {
      z_debug ("No colorable objects selected for color change");
      return false;
    }

  // Skip the push when no selected object would actually change, to
  // avoid no-op undo entries
  const bool any_change =
    std::ranges::any_of (colorable, [&color] (const auto &obj) {
      auto * color_obj = obj->color ();
      return color_obj != nullptr
             && (!color_obj->useColor () || color_obj->color () != color);
    });
  if (!any_change)
    {
      return true;
    }

  undo::UndoStack::ScopedMacro macro (
    undo_stack_,
    QObject::tr ("Set Color of %1 Objects").arg (colorable.size ()));
  for (auto * obj : colorable)
    {
      undo_stack_.push (
        std::make_unique<commands::ChangeArrangerObjectColorCommand> (
          *obj, object_factory_.registry (), color));
    }

  return true;
}

bool
ArrangerObjectSelectionOperator::unsetColor (
  QItemSelectionModel * selectionModel)
{
  auto       selected_objects = extractSelectedObjects (selectionModel);
  const auto colorable = colorable_objects_of (selected_objects);
  if (colorable.empty ())
    {
      z_debug ("No colorable objects selected for color reset");
      return false;
    }

  // Skip the push when no selected object would actually change, to
  // avoid no-op undo entries
  const bool any_change = std::ranges::any_of (colorable, [] (const auto &obj) {
    auto * color_obj = obj->color ();
    return color_obj != nullptr && color_obj->useColor ();
  });
  if (!any_change)
    {
      return true;
    }

  undo::UndoStack::ScopedMacro macro (
    undo_stack_,
    QObject::tr ("Reset Color of %1 Objects").arg (colorable.size ()));
  for (auto * obj : colorable)
    {
      undo_stack_.push (
        std::make_unique<commands::ChangeArrangerObjectColorCommand> (
          *obj, object_factory_.registry (), std::nullopt));
    }

  return true;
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

  std::vector<structure::arrangement::AudioClip *> targets;
  for (const auto &obj_ref : selected_objects)
    {
      auto * clip = obj_ref.get_object_as<structure::arrangement::AudioClip> ();
      if (clip != nullptr)
        targets.push_back (clip);
    }

  if (targets.empty ())
    {
      z_debug ("No audio clips selected");
      return false;
    }

  undo::UndoStack::ScopedMacro macro (
    undo_stack_,
    QObject::tr ("Change Timestretch Algorithm on %1 Clip(s)")
      .arg (targets.size ()));
  for (auto * clip : targets)
    {
      undo_stack_.push (
        std::make_unique<commands::ChangeUuidIdentifiableObjectPropertyCommand> (
          *clip, object_factory_.registry (),
          QStringLiteral ("stretchAlgorithm"), QVariant::fromValue (algorithm),
          commands::Command::EngineRequirement::None));
    }

  return true;
}

bool
ArrangerObjectSelectionOperator::setTimebaseOverride (
  QItemSelectionModel * selectionModel,
  dsp::Timebase         timebase)
{
  auto selected_objects = extractSelectedObjects (selectionModel);
  if (selected_objects.empty ())
    {
      z_debug ("No objects selected for timebase override");
      return false;
    }

  undo::UndoStack::ScopedMacro macro (
    undo_stack_, QObject::tr ("Set Timebase Override"));
  for (const auto &obj_ref : selected_objects)
    {
      auto obj_var = utils::convert_to_variant_qobj<
        structure::arrangement::ArrangerObjectPtrVariant> (obj_ref.get ());
      std::visit (
        [&] (const auto &obj) {
          using ObjectT = utils::base_type<decltype (obj)>;
          if constexpr (structure::arrangement::ClipObject<ObjectT>)
            {
              undo_stack_.push (
                std::make_unique<commands::ChangeTimebaseOverrideCommand> (
                  *obj->timebaseProvider (), timebase));
            }
        },
        obj_var);
    }
  return true;
}

bool
ArrangerObjectSelectionOperator::clearTimebaseOverride (
  QItemSelectionModel * selectionModel)
{
  auto selected_objects = extractSelectedObjects (selectionModel);
  if (selected_objects.empty ())
    {
      z_debug ("No objects selected for timebase clear");
      return false;
    }

  undo::UndoStack::ScopedMacro macro (
    undo_stack_, QObject::tr ("Clear Timebase Override"));
  for (const auto &obj_ref : selected_objects)
    {
      auto obj_var = utils::convert_to_variant_qobj<
        structure::arrangement::ArrangerObjectPtrVariant> (obj_ref.get ());
      std::visit (
        [&] (const auto &obj) {
          using ObjectT = utils::base_type<decltype (obj)>;
          if constexpr (structure::arrangement::ClipObject<ObjectT>)
            {
              undo_stack_.push (
                std::make_unique<commands::ChangeTimebaseOverrideCommand> (
                  *obj->timebaseProvider (), std::nullopt));
            }
        },
        obj_var);
    }
  return true;
}

bool
ArrangerObjectSelectionOperator::selectionHasTimebaseProviders (
  QItemSelectionModel * selectionModel) const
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
