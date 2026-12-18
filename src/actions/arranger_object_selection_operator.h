// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <functional>
#include <span>
#include <string_view>
#include <vector>

#include "commands/resize_arranger_objects_command.h"
#include "dsp/curve.h"
#include "dsp/musical_scale.h"
#include "dsp/timebase.h"
#include "dsp/timestretch_engine.h"
#include "services/clipboard.h"
#include "structure/arrangement/arranger_object.h"
#include "structure/arrangement/audio_clip.h"
#include "structure/arrangement/automation_point.h"
#include "structure/arrangement/clip.h"
#include "structure/arrangement/midi_clip.h"
#include "structure/arrangement/scale_object.h"
#include "structure/tracks/track.h"
#include "undo/undo_stack.h"

#include <QColor>
#include <QItemSelectionModel>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::operations
{
class OperationDispatcher;
struct OperationReport;
}

namespace zrythm::actions
{
class ArrangerObjectSelectionOperator : public QObject
{
  Q_OBJECT
  Q_PROPERTY (
    bool canPasteObjects READ canPasteObjects NOTIFY canPasteObjectsChanged FINAL)
  QML_ELEMENT
  QML_UNCREATABLE ("")
  QML_EXTENDED_NAMESPACE (zrythm::commands)

public:
  using SelectedObjectsVector =
    std::vector<structure::arrangement::ArrangerObjectUuidReference>;

  /** Returns the track that owns a timeline object, or null. */
  using TrackForObjectProvider = std::function<structure::tracks::Track *(
    structure::arrangement::ArrangerObject *)>;

  /**
   * @brief Constructs a session-scoped selection operator.
   *
   * @p operation_dispatcher runs the operations the methods of this
   * class call.
   *
   * The selection model is passed per operation, so this object holds no
   * view state. Parent it to an object that outlives everything the
   * callbacks capture (in the application, the owning session).
   */
  explicit ArrangerObjectSelectionOperator (
    undo::UndoStack                 &undoStack,
    operations::OperationDispatcher &operation_dispatcher,
    TrackForObjectProvider           trackForObjectProvider,
    services::Clipboard             &clipboard,
    QObject *                        parent = nullptr);

Q_SIGNALS:
  /**
   * @brief Emitted when an edit of this operator is refused (a delete,
   * a cut, a duplication, a paste or a function; for example one that
   * would place a time signature off a bar boundary), with the reason.
   * A refused move or resize is logged and emits no signal.
   */
  void operationRefused (const QString &reason);

  /**
   * @brief Emitted after a paste whose content had to be modified (e.g.
   * audio content dropped because it lives in another project's pool).
   *
   * The UI is expected to surface the summary to the user.
   */
  void pasteContentModified (const QString &summary);

  void canPasteObjectsChanged ();

public:
  /** Whether the clipboard holds a pasteable arranger-object payload. */
  bool canPasteObjects () const { return clipboard_.has_arranger_objects (); }

  /**
   * @brief Moves the selected arranger objects by @p tick_delta ticks
   * through arranger.move.
   *
   * @return false when nothing is selected or the move did not apply;
   * a refusal or a failure is logged.
   */
  Q_INVOKABLE bool
  moveByTicks (QItemSelectionModel * selectionModel, double tick_delta);

  /**
   * @brief Raises or lowers the pitch of the selected MIDI notes by
   * @p pitch_delta semitones through note.transpose.
   *
   * @return false when nothing is selected, the selection holds an
   * object that is not a MIDI note, or the transpose did not apply; a
   * refusal or a failure is logged.
   */
  Q_INVOKABLE bool
  moveNotesByPitch (QItemSelectionModel * selectionModel, int pitch_delta);

  /**
   * @brief Shifts the velocities of the selected MIDI notes by
   * @p velocity_delta through note.shift_velocities, clamping the delta to
   * [-127, 127] and each note's velocity to [0, 127].
   *
   * @return false when no MIDI notes are selected or the shift did not apply;
   * a refusal or a failure is logged.
   */
  Q_INVOKABLE bool
  changeVelocities (QItemSelectionModel * selectionModel, int velocity_delta);

  /**
   * @brief Ramps the velocities of MIDI notes linearly through
   * note.ramp_velocities.
   *
   * Each affected note is set to the velocity of the line from
   * (@p start_ticks, @p start_value) to (@p end_ticks, @p end_value),
   * with endpoint values rounded and clamped to [0, 127].
   *
   * When at least one MIDI note is selected, only the selected notes are
   * affected; selected notes outside the line's tick span get the nearest
   * endpoint's value. Otherwise, all notes of @p clip whose position is
   * inside the line's tick span are affected.
   *
   * @return false when no notes are targeted or the ramp did not apply; a
   * refusal or a failure is logged.
   */
  Q_INVOKABLE bool rampVelocities (
    QItemSelectionModel *              selectionModel,
    structure::arrangement::MidiClip * clip,
    double                             start_ticks,
    double                             start_value,
    double                             end_ticks,
    double                             end_value);

  /**
   * @brief Adds @p delta to the value of the selected automation
   * points through automation.shift_values.
   *
   * @return false when nothing is selected, the selection holds an
   * object that is not an automation point, or the shift did not
   * apply; a refusal or a failure is logged.
   */
  Q_INVOKABLE bool moveAutomationPointsByDelta (
    QItemSelectionModel * selectionModel,
    double                delta);

  /**
   * @brief Applies a transformative function to the selected MIDI notes,
   * through midi.apply_function.
   *
   * Non-note objects in the selection are skipped. When the function would
   * change nothing and add no notes, no command is pushed.
   *
   * @param selectionModel The editor's selection.
   * @param function_id The id of the structure::arrangement::MidiFunction
   * kind to apply.
   * @param options Parameter values by key, as declared by the kind;
   * values outside the declared ranges are refused.
   * @return false if no MIDI notes are selected, @p function_id is not a
   * known function, @p options holds an invalid value, or the operation did
   * not apply.
   */
  Q_INVOKABLE bool applyMidiFunction (
    QItemSelectionModel * selectionModel,
    const QString        &function_id,
    const QVariantMap    &options);

  /**
   * @brief Applies a transformative function to the selected automation
   * points, through automation.apply_function.
   *
   * Non-point objects in the selection are skipped. When the function would
   * change nothing, no command is pushed.
   *
   * @param selectionModel The editor's selection.
   * @param function_id The id of the structure::arrangement::AutomationFunction
   * kind to apply.
   * @return false if no automation points are selected or @p function_id is
   * not a known function or the operation did not apply.
   */
  Q_INVOKABLE bool applyAutomationFunction (
    QItemSelectionModel * selectionModel,
    const QString        &function_id);

  /**
   * @brief Applies a transformative function to @p clip's audio by
   * appending a transform entry through clip.add_audio_transform.
   *
   * @p selection_start_tick and @p selection_end_tick give the edited range
   * in clip content ticks. Passing a negative start tick or an empty or
   * reversed range (`selection_end_tick <= selection_start_tick`) applies
   * the function to the clip's full audio source.
   *
   * @param clip The audio clip being edited.
   * @param selection_start_tick First content tick of the edited range, or a
   * negative value for the clip's full audio source.
   * @param selection_end_tick Last content tick of the edited range
   * (exclusive).
   * @param function_id The id of the structure::arrangement::AudioFunction
   * kind to apply.
   * @param options Function options by key ("curve_algorithm",
   * "curviness" for the fades).
   * @return false if @p clip is not an audio clip, @p function_id is not a
   * known function, @p options holds an invalid value, or the delegated
   * operation refuses or fails.
   */
  Q_INVOKABLE bool applyAudioFunction (
    structure::arrangement::Clip * clip,
    double                         selection_start_tick,
    double                         selection_end_tick,
    const QString                 &function_id,
    const QVariantMap             &options);

  /**
   * @brief Moves a transform entry within an audio clip's entry list
   * through clip.move_audio_transform.
   *
   * @param clip The audio clip being edited.
   * @param from_index Current index of the entry.
   * @param to_index Index the entry is moved to.
   * @return false if @p clip is not an audio clip or the delegated
   * operation refuses or fails.
   */
  Q_INVOKABLE bool moveAudioTransformEntry (
    structure::arrangement::Clip * clip,
    int                            from_index,
    int                            to_index);

  /**
   * @brief Removes a transform entry from an audio clip through
   * clip.remove_audio_transform.
   *
   * @param clip The audio clip being edited.
   * @param index Index of the entry.
   * @return false if @p clip is not an audio clip or the delegated
   * operation refuses or fails.
   */
  Q_INVOKABLE bool
  removeAudioTransformEntry (structure::arrangement::Clip * clip, int index);

  /**
   * @brief Enables or disables a transform entry through
   * clip.set_audio_transform_enabled.
   *
   * @param clip The audio clip being edited.
   * @param index Index of the entry.
   * @param enabled Whether the entry is applied when the clip is
   * rendered.
   * @return false if @p clip is not an audio clip or the delegated
   * operation refuses or fails.
   */
  Q_INVOKABLE bool setAudioTransformEntryEnabled (
    structure::arrangement::Clip * clip,
    int                            index,
    bool                           enabled);

  /**
   * @brief Materializes an audio clip's transform entries into its
   * audio through clip.bake_audio.
   *
   * The clip's entries are replaced with the baked audio; undo restores
   * both the entry list and the clip's original audio.
   *
   * @param clip The audio clip being edited.
   * @return false if @p clip is not an audio clip or the delegated
   * operation refuses or fails.
   */
  Q_INVOKABLE bool bakeAudioClip (structure::arrangement::Clip * clip);

  /**
   * @brief Resizes the selected objects at one edge through
   * arranger.resize, clip.resize_loop or clip.resize_fade.
   *
   * @p type selects the operation: Bounds resizes the bounds of clips
   * and MIDI notes, LoopPoints the bounds of clips while their loop
   * points stay, and Fades the fades of audio clips. @p direction is
   * the edge. @p delta is the number of ticks the edge moves by, to
   * the right when positive; a fade gets longer when it is positive.
   * A delta of zero returns true and pushes no command.
   *
   * @return false when nothing is selected, the selection holds an
   * object the operation cannot take, or the resize did not apply; a
   * refusal or a failure is logged.
   */
  Q_INVOKABLE bool resizeObjects (
    QItemSelectionModel *     selectionModel,
    commands::ResizeType      type,
    commands::ResizeDirection direction,
    double                    delta);

  Q_INVOKABLE bool deleteObjects (QItemSelectionModel * selectionModel);

  /**
   * @brief Deletes the given object.
   *
   * Unlike deleteObjects(), this does not operate on the selection.
   * The removal is one undo step of its own. Inside an undo macro the
   * caller opened, it joins that macro, so deleting several objects
   * under one macro is one undo step.
   *
   * @return false if @p object is null or the removal did not apply.
   * A refusal is logged, and operationRefused() carries its reason
   * once per open undo macro and once per call outside a macro.
   */
  Q_INVOKABLE bool
  deleteObject (structure::arrangement::ArrangerObject * object);

  /**
   * @brief Splits the selected objects that span @p ticks through
   * arranger.split.
   *
   * Objects in the selection that cannot be split at @p ticks are
   * skipped.
   *
   * @return false when nothing is selected, no selected object spans
   * @p ticks, or the split did not apply; a refusal or a failure is
   * logged and emitted through operationRefused().
   */
  Q_INVOKABLE bool
  cutObjectsAt (QItemSelectionModel * selectionModel, double ticks);

  /**
   * @brief Splits every splittable object spanning the timeline position
   * @p ticks.
   *
   * When @p clip is non-null, splits its MIDI notes or chord objects
   * through clip.split_contents after mapping @p ticks to clip content
   * ticks. Otherwise splits every clip on the timeline through
   * arranger.split_timeline.
   *
   * @return false when no object spans @p ticks or the split did not
   * apply; a refusal or a failure is logged and emitted through
   * operationRefused().
   */
  Q_INVOKABLE bool
  cutAllObjectsAt (double ticks, structure::arrangement::Clip * clip);

  /**
   * @brief Clones the selected objects in place through arranger.duplicate
   * at tick offset 0.
   *
   * @return false when nothing is selected or the clone did not apply; a
   * refusal or a failure is logged and emitted through operationRefused().
   */
  Q_INVOKABLE bool cloneObjects (QItemSelectionModel * selectionModel);

  /**
   * @brief Copies the selected copyable objects to the clipboard through
   * arranger.copy.
   *
   * Non-copyable objects (such as the song start and end markers) are skipped
   * before invoking the operation.
   *
   * @return false when nothing copyable is selected or the copy did not
   * apply; a refusal or failure is logged and emitted through
   * operationRefused().
   */
  Q_INVOKABLE bool copyObjects (QItemSelectionModel * selectionModel);

  /**
   * @brief Cuts the selected objects to the clipboard through arranger.cut.
   *
   * @return false when nothing is selected or the cut did not apply; a
   * refusal or failure is logged and emitted through operationRefused().
   */
  Q_INVOKABLE bool cutObjects (QItemSelectionModel * selectionModel);

  /**
   * @brief Duplicates the selected objects through arranger.duplicate with
   * automatic span-based placement, without touching the clipboard.
   *
   * @return The new objects' UUIDs, or an empty list when nothing is
   * selected or the duplication did not apply; a refusal or a failure is
   * logged and emitted through operationRefused().
   */
  Q_INVOKABLE QVariantList
  duplicateObjects (QItemSelectionModel * selectionModel);

  /**
   * @brief Pastes the clipboard's arranger objects onto the timeline at
   * @p playheadTicks through arranger.paste.
   *
   * Lane clips attach to @p targetTrack when provided and compatible;
   * singleton owners (marker track, chord track, tempo object manager) come
   * from the session environment. Emits pasteContentModified() when
   * the paste report carries warnings.
   *
   * @return The pasted objects' UUIDs, or an empty list when the clipboard is
   * empty or the paste did not apply.
   */
  Q_INVOKABLE QVariantList pasteObjectsOnTimeline (
    structure::tracks::Track * targetTrack,
    double                     playheadTicks);

  /**
   * @brief Pastes the clipboard's arranger objects into @p clip at content
   * position @p positionTicks through clip.paste_contents.
   *
   * @return The pasted objects' UUIDs, or an empty list when @p clip is null,
   * the clipboard is empty, or the paste did not apply.
   */
  Q_INVOKABLE QVariantList pasteObjectsIntoClip (
    structure::arrangement::Clip * clip,
    double                         positionTicks);

  /**
   * @brief Toggles the muted state of all selected muteable objects through
   * arranger.mute or arranger.unmute, using the opposite of the first
   * selected muteable object's state.
   */
  Q_INVOKABLE bool toggleMute (QItemSelectionModel * selectionModel);

  /**
   * @brief Sets the custom color of all selected clips through clip.set_color.
   */
  Q_INVOKABLE bool
  setColor (QItemSelectionModel * selectionModel, const QColor &color);

  /**
   * @brief Resets the color of all selected clips to their owner's color
   * through clip.unset_color.
   */
  Q_INVOKABLE bool unsetColor (QItemSelectionModel * selectionModel);

  /// True when at least one selected object can have a color.
  Q_INVOKABLE static bool
  selectionHasColorableObjects (QItemSelectionModel * selectionModel);

  /// The first selected object that can have a color, or null.
  Q_INVOKABLE static structure::arrangement::ArrangerObject *
  firstSelectedColorableObject (QItemSelectionModel * selectionModel);

  /// The track owning the first selected colorable object, or null.
  Q_INVOKABLE structure::tracks::Track *
  firstSelectedColorableObjectTrack (QItemSelectionModel * selectionModel);

  /**
   * @brief Sets the timestretch mode of all selected audio clips through
   * clip.set_timestretch_mode.
   */
  Q_INVOKABLE bool setStretchAlgorithm (
    QItemSelectionModel *          selectionModel,
    dsp::StretchOptions::Algorithm algorithm);

  /**
   * @brief Sets a per-clip timebase override on all selected clips through
   * clip.set_timebase.
   */
  Q_INVOKABLE bool setTimebaseOverride (
    QItemSelectionModel * selectionModel,
    dsp::Timebase         timebase);

  /**
   * @brief Clears the per-clip timebase override on all selected clips through
   * clip.clear_timebase.
   */
  Q_INVOKABLE bool clearTimebaseOverride (QItemSelectionModel * selectionModel);

  /// Returns true if any selected object has a timebase provider (i.e., is a
  /// clip).
  Q_INVOKABLE static bool
  selectionHasTimebaseProviders (QItemSelectionModel * selectionModel);

  /**
   * @brief Sets the root key and the scale type of @p scaleObject
   * through scale.set_root_key and scale.set_scale_type.
   *
   * A part equal to the current one keeps its value. A call that
   * changes both parts is one undo step, "Edit Scale".
   *
   * @return false if @p scaleObject is null or an edit did not apply;
   * a refusal or a failure is logged.
   */
  Q_INVOKABLE bool setScale (
    structure::arrangement::ScaleObject * scaleObject,
    dsp::MusicalNote                      rootKey,
    dsp::MusicalScale::ScaleType          scaleType);

  /**
   * @brief Sets the curve of the fade-in or the fade-out of @p clip
   * through clip.set_fade_curve.
   *
   * @p edge selects the fade. A value equal to the current one keeps
   * the algorithm or the curviness.
   *
   * @return false if @p clip is null or the edit did not apply; a
   * refusal or a failure is logged.
   */
  Q_INVOKABLE bool setFadeCurve (
    structure::arrangement::AudioClip * clip,
    commands::ResizeDirection           edge,
    dsp::CurveOptions::Algorithm        algorithm,
    double                              curviness);

  /**
   * @brief Makes the fade-in or the fade-out of @p clip longer or
   * shorter through clip.resize_fade.
   *
   * @p edge selects the fade. @p delta is the number of ticks the fade
   * gets longer by; a negative number makes it shorter. A delta of
   * zero returns true and pushes no command.
   *
   * @return false if @p clip is null or the resize did not apply; a
   * refusal or a failure is logged.
   */
  Q_INVOKABLE bool resizeFade (
    structure::arrangement::AudioClip * clip,
    commands::ResizeDirection           edge,
    double                              delta);

  /**
   * @brief Sets the curve from @p point to the next automation point
   * through automation.set_curve.
   *
   * A value equal to the current one keeps the algorithm or the
   * curviness.
   *
   * @return false if @p point is null or the edit did not apply; a
   * refusal or a failure is logged.
   */
  Q_INVOKABLE bool setAutomationCurve (
    structure::arrangement::AutomationPoint * point,
    dsp::CurveOptions::Algorithm              algorithm,
    double                                    curviness);

private:
  static auto
  extractSelectedObjects (const QItemSelectionModel * selectionModel)
    -> SelectedObjectsVector;

  /**
   * @brief The objects of @p objects that still exist.
   *
   * A reference whose object is gone names nothing to edit.
   */
  static std::vector<structure::arrangement::ArrangerObject *>
  live_objects (const SelectedObjectsVector &objects);

  /**
   * @brief Logs the report of an edit @p what ("Moving objects") that
   * did not apply. A refused call is logged as a warning, a failed
   * call as an error.
   */
  static void log_edit_problem (
    std::string_view                   what,
    const operations::OperationReport &report);

  /**
   * @brief Removes @p objects through the arranger.remove operation.
   *
   * @return The report of the call.
   */
  [[nodiscard]] operations::OperationReport
  remove_objects (std::vector<structure::arrangement::ArrangerObject *> objects);

  /**
   * @brief Logs the report of an operation @p what that did not apply
   * and emits operationRefused() with its reason. A failed call is
   * logged as an error.
   */
  void report_operation_problem (
    std::string_view                   what,
    const operations::OperationReport &report);

  /**
   * @brief Logs @p reason and emits operationRefused().
   */
  void refuse_operation (const QString &reason);

  /**
   * @brief Returns @p clip as an audio clip, or refuses the operation and
   * returns null when @p clip is null or of another type.
   */
  [[nodiscard]] structure::arrangement::AudioClip *
  require_audio_clip (structure::arrangement::Clip * clip);

  /**
   * @brief Filters @p objects down to the copyable ones, logging a warning
   * per skipped object (e.g. the start/end markers).
   */
  [[nodiscard]] static std::vector<structure::arrangement::ArrangerObject *>
  copyable_objects (
    std::span<structure::arrangement::ArrangerObject * const> objects);

  /**
   * @brief Translates the report of a paste operation into the list of pasted
   * UUIDs, emitting operationRefused() on failure and pasteContentModified()
   * when the paste report carries warnings.
   */
  [[nodiscard]] QVariantList
  handle_paste_report (const operations::OperationReport &report);

private:
  undo::UndoStack                 &undo_stack_;
  operations::OperationDispatcher &operation_dispatcher_;
  TrackForObjectProvider           track_for_object_provider_;
  services::Clipboard             &clipboard_;

  /**
   * Whether operationRefused() was emitted for a refusal of
   * deleteObject() inside the undo macro that is open.
   */
  bool delete_refusal_emitted_{};
};

} // namespace zrythm::actions
