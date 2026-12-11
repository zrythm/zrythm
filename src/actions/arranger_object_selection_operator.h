// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <expected>
#include <functional>
#include <memory>
#include <string_view>
#include <unordered_map>

#include "commands/change_qobject_property_command.h"
#include "commands/resize_arranger_objects_command.h"
#include "services/clipboard.h"
#include "structure/arrangement/arranger_object_factory.h"
#include "structure/arrangement/arranger_object_fwd.h"
#include "structure/arrangement/arranger_object_owner_variant.h"
#include "structure/arrangement/tempo_object_manager.h"
#include "structure/tracks/track_fwd.h"
#include "undo/undo_stack.h"
#include "utils/units.h"

#include <QItemSelectionModel>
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
  using ArrangerObjectOwnerPtrVariant =
    structure::arrangement::ArrangerObjectOwnerPtrVariant;
  using ObjectOwnerProvider = std::function<ArrangerObjectOwnerPtrVariant (
    structure::arrangement::ArrangerObjectPtrVariant)>;

  /** Returns the track that owns a timeline object, or null. */
  using TrackForObjectProvider = std::function<structure::tracks::Track *(
    structure::arrangement::ArrangerObject *)>;

  /// Visitor invoked by TimelineObjectsEnumerator for each object.
  using ArrangerObjectVisitor =
    std::function<void (structure::arrangement::ArrangerObjectUuidReference)>;

  /**
   * @brief Returns the persistent identity of the project the selection
   * operator acts on (Project::project_id(), a UUID that survives reloads
   * and is regenerated on Save As).
   *
   * Copied payloads record it as their source project identity. Paste
   * decisions about unresolvable content are registry-membership based
   * (see ClipboardPayload::filtered_for_target()); project identity is
   * a routing input for track and plugin pastes.
   */
  using ProjectIdProvider = std::function<QString ()>;

  /**
   * @brief Enumerates every arranger object owned by the tracklist (all
   * clips, markers and scale objects across all tracks, lanes and automation
   * lanes), without any filtering.
   *
   * Used by cutAllObjectsAt().
   */
  using TimelineObjectsEnumerator = std::function<void (ArrangerObjectVisitor)>;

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
    undo::UndoStack                               &undoStack,
    operations::OperationDispatcher               &operation_dispatcher,
    ObjectOwnerProvider                            objectOwnerProvider,
    TrackForObjectProvider                         trackForObjectProvider,
    structure::arrangement::ArrangerObjectFactory &objectFactory,
    structure::project::ProjectRegistry           &projectRegistry,
    services::Clipboard                           &clipboard,
    ProjectIdProvider                              projectIdProvider,
    TimelineObjectsEnumerator                      timelineObjectsEnumerator,
    QObject *                                      parent = nullptr);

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

  Q_INVOKABLE bool
  changeVelocities (QItemSelectionModel * selectionModel, int velocity_delta);

  /**
   * @brief Ramps the velocities of MIDI notes linearly.
   *
   * Each affected note is set to the velocity of the line from
   * (@p start_ticks, @p start_value) to (@p end_ticks, @p end_value),
   * evaluated at the note's timeline position and clamped to [0, 127].
   *
   * When at least one MIDI note is selected, only the selected notes are
   * affected; selected notes outside the line's tick span get the nearest
   * endpoint's value. Otherwise, all notes of @p clip whose position is
   * inside the line's tick span are affected. All inside a single undo
   * macro.
   *
   * @return false if no notes are affected.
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
   * in a single undo step.
   *
   * Non-note objects in the selection are skipped. Functions that add
   * notes (Flam) push one add command per new note inside the same undo
   * macro, with each new note cloned from its source note and given the
   * computed grace-note state. When the function would change nothing, no
   * command is pushed.
   *
   * @param selectionModel The editor's selection.
   * @param function_id The id of the structure::arrangement::MidiFunction
   * kind to apply.
   * @param options Parameter values by key, as declared by the kind;
   * values outside the declared ranges are refused.
   * @return false if no MIDI notes are selected, @p function_id is not a
   * known function or @p options holds an invalid value.
   */
  Q_INVOKABLE bool applyMidiFunction (
    QItemSelectionModel * selectionModel,
    const QString        &function_id,
    const QVariantMap    &options);

  /**
   * @brief Applies a transformative function to the selected automation
   * points, in a single undo step.
   *
   * Non-point objects in the selection are skipped. When the function would
   * change nothing, no command is pushed.
   *
   * @param selectionModel The editor's selection.
   * @param function_id The id of the structure::arrangement::AutomationFunction
   * kind to apply.
   * @return false if no automation points are selected or @p function_id is
   * not a known function.
   */
  Q_INVOKABLE bool applyAutomationFunction (
    QItemSelectionModel * selectionModel,
    const QString        &function_id);

  /**
   * @brief Applies a transformative function to @p clip's audio by
   * appending a transform entry to the clip, in a single undo step.
   *
   * @p selection_start_tick and @p selection_end_tick give the edited range
   * in clip content ticks; pass a negative start tick to apply the function
   * to the clip's audible span. Fade functions require a selected range.
   *
   * @param clip The audio clip being edited.
   * @param selection_start_tick First content tick of the edited range, or a
   * negative value for the clip's audible span.
   * @param selection_end_tick Last content tick of the edited range
   * (exclusive).
   * @param function_id The id of the structure::arrangement::AudioFunction
   * kind to apply.
   * @param options Function options by key ("curveAlgorithm",
   * "curviness" for the fades).
   * @return false if the clip is not an audio clip, has no audio, @p
   * function_id is not a known function, a fade is requested without a
   * selected range, or an option is invalid.
   */
  Q_INVOKABLE bool applyAudioFunction (
    structure::arrangement::Clip * clip,
    double                         selection_start_tick,
    double                         selection_end_tick,
    const QString                 &function_id,
    const QVariantMap             &options);

  /**
   * @brief Moves a transform entry within an audio clip's entry list.
   *
   * @param clip The audio clip being edited.
   * @param from_index Current index of the entry.
   * @param to_index Index the entry is moved to.
   * @return false if @p clip is not an audio clip or an index is out of
   * range.
   */
  Q_INVOKABLE bool moveAudioTransformEntry (
    structure::arrangement::Clip * clip,
    int                            from_index,
    int                            to_index);

  /**
   * @brief Removes a transform entry from an audio clip.
   *
   * @param clip The audio clip being edited.
   * @param index Index of the entry.
   * @return false if @p clip is not an audio clip or @p index is out of
   * range.
   */
  Q_INVOKABLE bool
  removeAudioTransformEntry (structure::arrangement::Clip * clip, int index);

  /**
   * @brief Enables or disables a transform entry.
   *
   * @param clip The audio clip being edited.
   * @param index Index of the entry.
   * @param enabled Whether the entry is applied when the clip is
   * rendered.
   * @return false if @p clip is not an audio clip or @p index is out of
   * range.
   */
  Q_INVOKABLE bool setAudioTransformEntryEnabled (
    structure::arrangement::Clip * clip,
    int                            index,
    bool                           enabled);

  /**
   * @brief Materializes an audio clip's transform entries into its
   * audio, in a single undo step.
   *
   * The clip's entries are replaced with the baked audio; undo restores
   * both the entry list and the clip's original audio.
   *
   * @param clip The audio clip being edited.
   * @return false if @p clip is not an audio clip, has no audio, has no
   * entries, or the bake fails.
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
   * @brief Cuts the selected cuttable objects at the given timeline position.
   *
   * Only objects that strictly span @p ticks are cut (see is_cuttable_at()):
   * bounded objects (clips, notes) and chord objects. For bounded objects,
   * each cut resizes the original object to end at @p ticks and adds a clone
   * starting at @p ticks that plays back identically to the original. For
   * chord objects (unbounded — each chord plays until the next one), the cut
   * adds a clone at @p ticks, which automatically ends the original's
   * effective span. All inside a single undo macro.
   */
  Q_INVOKABLE bool
  cutObjectsAt (QItemSelectionModel * selectionModel, double ticks);

  /**
   * @brief Cuts every cuttable object spanning the given timeline position.
   *
   * If @p clip is non-null, cuts the cuttable children of that clip (editor
   * context, e.g. MIDI notes in the piano roll); otherwise cuts across the
   * whole timeline using the @ref TimelineObjectsEnumerator given at
   * construction.
   */
  Q_INVOKABLE bool
  cutAllObjectsAt (double ticks, structure::arrangement::Clip * clip);

  Q_INVOKABLE bool cloneObjects (QItemSelectionModel * selectionModel);

  /**
   * @brief Copies the selected objects to the clipboard.
   *
   * Non-copyable objects (e.g. the start/end markers) are skipped with a
   * warning. The payload records the earliest selected position as the
   * paste anchor and, for lane clips, the source lane index.
   *
   * @return false if nothing copyable is selected.
   */
  Q_INVOKABLE bool copyObjects (QItemSelectionModel * selectionModel);

  /**
   * @brief Copies the selected objects to the clipboard and deletes them,
   * in a single undo step.
   *
   * @return false if nothing selected or some object is not deletable (in
   * which case nothing is copied or deleted).
   */
  Q_INVOKABLE bool cutObjects (QItemSelectionModel * selectionModel);

  /**
   * @brief Duplicates the selected objects: each is cloned and shifted by
   * the selection's tick span, in a single undo step, without touching the
   * clipboard.
   *
   * @return The new objects' UUIDs, or an empty list on failure.
   */
  Q_INVOKABLE QVariantList
  duplicateObjects (QItemSelectionModel * selectionModel);

  /**
   * @brief Pastes the clipboard's arranger objects onto the timeline so
   * that the earliest pasted object lands at @p playheadTicks.
   *
   * Owners for the object types that live on singleton tracks are passed
   * by the caller. Incompatible objects are skipped with a warning (lane
   * clips pasted only onto tracks with matching lanes, automation clips
   * and editor objects are not pastable on the timeline); the imports of
   * skipped roots are rolled back. If nothing can be pasted, all imported
   * payload content is discarded and an empty list returned; otherwise
   * each pasted root is attached with one undoable command inside a
   * single undo macro.
   *
   * @pre Every passed owner must be registered in the project registry:
   * pastes resolve their targets' owners through it. An owner failing
   * this is refused before any payload content is imported.
   *
   * @return The pasted objects' UUIDs (for selection), or an empty list on
   * failure.
   */
  Q_INVOKABLE QVariantList pasteObjectsOnTimeline (
    structure::tracks::Track *                   targetTrack,
    structure::tracks::MarkerTrack *             markerTrack,
    structure::tracks::ChordTrack *              chordTrack,
    structure::arrangement::TempoObjectManager * tempoObjectManager,
    double                                       playheadTicks);

  /**
   * @brief Pastes the clipboard's arranger objects into @p clip (editor
   * context), so that the earliest pasted object lands at @p
   * positionTicks in the clip's content space.
   *
   * Objects that the clip type does not own are skipped with a warning.
   *
   * @return The pasted objects' UUIDs (for selection), or an empty list on
   * failure.
   */
  Q_INVOKABLE QVariantList pasteObjectsIntoClip (
    structure::arrangement::Clip * clip,
    double                         positionTicks);

  Q_INVOKABLE bool toggleMute (QItemSelectionModel * selectionModel);

  /// Sets the color of all selected objects that can have a color.
  Q_INVOKABLE bool
  setColor (QItemSelectionModel * selectionModel, const QColor &color);

  /// Resets the color of all selected objects that can have a color to
  /// their owner's color.
  Q_INVOKABLE bool unsetColor (QItemSelectionModel * selectionModel);

  /// True when at least one selected object can have a color.
  Q_INVOKABLE bool
  selectionHasColorableObjects (QItemSelectionModel * selectionModel);

  /// The first selected object that can have a color, or null.
  Q_INVOKABLE structure::arrangement::ArrangerObject *
  firstSelectedColorableObject (QItemSelectionModel * selectionModel);

  /// The track owning the first selected colorable object, or null.
  Q_INVOKABLE structure::tracks::Track *
  firstSelectedColorableObjectTrack (QItemSelectionModel * selectionModel);

  /// Sets the timestretch algorithm on all selected AudioClips.
  Q_INVOKABLE bool setStretchAlgorithm (
    QItemSelectionModel *          selectionModel,
    dsp::StretchOptions::Algorithm algorithm);

  /// Sets a per-clip timebase override on all selected clips.
  Q_INVOKABLE bool setTimebaseOverride (
    QItemSelectionModel * selectionModel,
    dsp::Timebase         timebase);

  /// Clears the per-clip timebase override on all selected clips
  /// (inherit from parent provider).
  Q_INVOKABLE bool clearTimebaseOverride (QItemSelectionModel * selectionModel);

  /// Returns true if any selected object has a timebase provider (i.e., is a
  /// clip).
  Q_INVOKABLE bool
  selectionHasTimebaseProviders (QItemSelectionModel * selectionModel) const;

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
   * @brief Cuts the given objects at @p ticks inside a single undo macro.
   *
   * @pre @p objects only contains objects that strictly span @p ticks (see
   * is_cuttable_at()).
   */
  bool cut_objects (const SelectedObjectsVector &objects, double ticks);

  /**
   * @brief Returns whether the object can be cut at the given timeline
   * position.
   *
   * Bounded objects (clips, notes) are cuttable strictly inside their span.
   * Chord objects, though unbounded, effectively span until the next chord
   * or the clip's end and are cuttable strictly inside that span.
   */
  static bool is_cuttable_at (
    const structure::arrangement::ArrangerObjectUuidReference &obj_ref,
    double                                                     ticks);

  /**
   * @brief Returns whether is_arranger_object_copyable() holds for every
   * object.
   */
  static bool all_objects_copyable (const SelectedObjectsVector &objects);

  /**
   * @brief A payload prepared for pasting: identity-regenerated, filtered
   * for this project and imported into the registry.
   */
  struct PreparedPaste
  {
    structure::project::ClipboardPayload payload;
    /** Source lane index per pasted lane-clip root. */
    std::unordered_map<structure::arrangement::ArrangerObjectUuid, std::size_t>
      lane_indices;
    /** Shift applied to pasted positions: paste position - anchor. */
    units::precise_tick_t delta;
    /** IDs of the objects newly registered by import_into(). */
    std::vector<QUuid> imported_ids;
    /** Pool-bound audio objects the target project cannot resolve (dropped
     * from a cross-project payload). */
    std::size_t dropped_audio_objects = 0;
    /** External references that did not resolve in the target project and
     * were severed. */
    std::size_t severed_references = 0;
  };

  /**
   * @brief Resolves the owner for one pasted root, or std::nullopt if the
   * root cannot be pasted into the target context (with a warning logged).
   *
   * @param paste The prepared paste (lane indices for lane clips).
   * @param root_uuid UUID of the root being resolved.
   * @param obj_var Pointer variant of the imported root object.
   */
  using PasteOwnerResolver = std::function<std::optional<
    ArrangerObjectOwnerPtrVariant> (
    const PreparedPaste                              &paste,
    const structure::arrangement::ArrangerObjectUuid &root_uuid,
    structure::arrangement::ArrangerObjectPtrVariant  obj_var)>;

  /**
   * @brief Memoizes object_owner_provider_ results for one operation.
   *
   * The provider scans all tracks and lanes per call; an operation that
   * resolves the same object's owner more than once resolves it once
   * instead.
   */
  class OwnerResolver
  {
  public:
    explicit OwnerResolver (const ObjectOwnerProvider &provider)
        : provider_ (provider)
    {
    }

    ArrangerObjectOwnerPtrVariant
    resolve (const structure::arrangement::ArrangerObjectPtrVariant &obj_var);

  private:
    const ObjectOwnerProvider &provider_;
    std::unordered_map<const QObject *, ArrangerObjectOwnerPtrVariant> cache_;
  };

  /**
   * @brief Constructs one remove command per object in @p objects.
   *
   * All owners are resolved first and all commands are constructed before
   * any is returned: an unresolvable owner or a construction failure
   * (owner validation) refuses the whole batch.
   *
   * @return The commands to push, or a user-facing refusal reason.
   */
  [[nodiscard]] std::expected<
    std::vector<std::unique_ptr<commands::Command>>,
    QString>
  remove_commands_for (
    const SelectedObjectsVector &objects,
    OwnerResolver               &resolver);

  /**
   * @brief Returns whether every object in @p objects is deletable and
   * has an owner. @p resolver is shared across the phases of the
   * operation.
   */
  [[nodiscard]] bool can_delete_objects (
    const SelectedObjectsVector &objects,
    OwnerResolver               &resolver) const;

  /**
   * @brief Removes @p objects through the arranger.remove operation.
   *
   * @return The report of the call.
   */
  [[nodiscard]] operations::OperationReport
  remove_objects (std::vector<structure::arrangement::ArrangerObject *> objects);

  /**
   * @brief Logs the report of a removal that did not apply and emits
   * operationRefused() with its reason. A failed call is logged as an
   * error.
   */
  void report_removal_problem (const operations::OperationReport &report);

  /**
   * @brief Logs @p reason and emits operationRefused().
   */
  void refuse_operation (const QString &reason);

  /**
   * @brief Returns @p clip as an audio clip, or refuses the operation
   * and returns null when the clip is of another type.
   */
  structure::arrangement::AudioClip *
  audio_clip_for_transform_entries (structure::arrangement::Clip * clip);

  /**
   * @brief Pushes a command replacing the clip's transform entries with
   * @p entries.
   */
  void push_transform_entries (
    structure::arrangement::AudioClip                        &audio_clip,
    std::vector<structure::arrangement::AudioFunction::Entry> entries,
    const QString                                            &text);

  /**
   * @brief Returns the shift duplicates of @p objects are placed at: the
   * selection's span, or one bar for a zero-span selection, or
   * std::nullopt if no positive shift can be determined.
   */
  [[nodiscard]] static std::optional<units::precise_tick_t>
  duplicate_shift (const SelectedObjectsVector &objects);

  /**
   * @brief Returns the owner resolver pasting on the timeline: lane clips
   * into @p targetTrack's matching lane, markers into @p markerTrack,
   * scales/chord clips into @p chordTrack, tempo objects into @p
   * tempoObjectManager.
   */
  [[nodiscard]] PasteOwnerResolver timeline_paste_owner_resolver (
    structure::tracks::Track *                   targetTrack,
    structure::tracks::MarkerTrack *             markerTrack,
    structure::tracks::ChordTrack *              chordTrack,
    structure::arrangement::TempoObjectManager * tempoObjectManager) const;

  /**
   * @brief Returns the owner resolver pasting editor objects into @p clip
   * (notes/CC into MIDI clips, automation points into automation clips,
   * chords into chord clips, audio sources into audio clips).
   */
  [[nodiscard]] static PasteOwnerResolver
  clip_paste_owner_resolver (structure::arrangement::Clip * clip);

  /**
   * @brief Filters @p objects down to the copyable ones, logging a warning
   * per skipped object (e.g. the start/end markers).
   */
  [[nodiscard]] static SelectedObjectsVector
  copyable_objects (const SelectedObjectsVector &objects);

  /**
   * @brief Copies @p objects (already filtered by copyable_objects()) to
   * the clipboard.
   *
   * @return Whether a payload was stored on the clipboard.
   */
  [[nodiscard]] bool
  copy_objects (const SelectedObjectsVector &objects, OwnerResolver &resolver);

  /**
   * @brief Returns the clipboard's arranger-objects payload prepared for
   * pasting at @p position, or std::nullopt if the clipboard holds nothing
   * pasteable or the preparation failed.
   */
  [[nodiscard]] std::optional<PreparedPaste>
  prepare_paste (units::precise_tick_t position);

  /**
   * @brief Attaches the prepared paste's roots to the owners given by @p
   * resolve_owner, pushing one add command per attached root inside a
   * single undo macro.
   *
   * Imports of roots that cannot be attached are rolled back (all of them
   * if none attach).
   *
   * @return The new objects' UUIDs, or an empty list on failure.
   */
  [[nodiscard]] QVariantList attach_paste_targets (
    const PreparedPaste      &paste,
    const PasteOwnerResolver &resolve_owner);

  /**
   * @brief Result of cloning an arranger object for attachment: the
   * constructed add command (not yet pushed) and the clone's UUID.
   */
  struct CloneAndAttachResult
  {
    std::unique_ptr<commands::Command> command;
    QUuid                              new_id;
  };

  /**
   * @brief Clones @p obj_var with a fresh identity, applies @p mutate and
   * constructs an add command attaching the clone to its owner.
   *
   * If the object has no owner, the warning is logged, no command is
   * constructed and the clone is destroyed automatically once its last
   * reference goes away.
   *
   * @return The command and the clone's UUID, or std::nullopt if it could
   * not be attached.
   */
  std::optional<CloneAndAttachResult> clone_and_attach (
    structure::arrangement::ArrangerObjectPtrVariant obj_var,
    const std::function<void (structure::arrangement::ArrangerObject &)>
      &mutate = {});

  /**
   * @brief Returns the positions of @p objects in their own position
   * space, which is uniform per arranger pane (timeline or content).
   */
  static std::vector<units::precise_tick_t>
  object_positions (const SelectedObjectsVector &objects);

  /**
   * @brief Returns whether @p objects all live in the same position space
   * (all timeline or all clip-content objects).
   *
   * Anchor and span computations are meaningless across mixed spaces, so
   * callers refuse such selections.
   */
  [[nodiscard]] static bool
  selection_in_single_position_space (const SelectedObjectsVector &objects);

  /**
   * @brief Returns the end position of @p obj_var in its own position
   * space (loop-aware for clips, position + length for other bounded
   * objects, position for unbounded objects).
   */
  static units::precise_tick_t
  object_end_ticks (structure::arrangement::ArrangerObjectPtrVariant obj_var);

private:
  undo::UndoStack                               &undo_stack_;
  operations::OperationDispatcher               &operation_dispatcher_;
  ObjectOwnerProvider                            object_owner_provider_;
  TrackForObjectProvider                         track_for_object_provider_;
  structure::arrangement::ArrangerObjectFactory &object_factory_;
  structure::project::ProjectRegistry           &project_registry_;
  services::Clipboard                           &clipboard_;
  ProjectIdProvider                              project_id_provider_;
  TimelineObjectsEnumerator                      timeline_objects_enumerator_;

  /**
   * Whether operationRefused() was emitted for a refusal of
   * deleteObject() inside the undo macro that is open.
   */
  bool delete_refusal_emitted_{};
};

} // namespace zrythm::actions
