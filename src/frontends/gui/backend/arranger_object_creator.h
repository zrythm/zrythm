// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <string_view>

#include "dsp/chord_descriptor.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/scenes/clip_slot.h"
#include "structure/tracks/track_all.h"

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::operations
{
class OperationDispatcher;
struct OperationReport;
}

namespace zrythm::frontends::gui
{

/**
 * @brief Creates arranger objects by running the matching operation.
 *
 * Each add method runs the operation that creates the object and
 * returns the created object, or null when the operation did not
 * apply. A request that did not apply is logged and emitted through
 * refused().
 */
class ArrangerObjectCreator : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE ("One instance per project")

public:
  explicit ArrangerObjectCreator (
    operations::OperationDispatcher &operation_dispatcher,
    QObject *                        parent = nullptr)
      : QObject (parent), operation_dispatcher_ (operation_dispatcher)
  {
  }

  /** Adds a custom marker with @p name at @p startTicks. */
  Q_INVOKABLE structure::arrangement::Marker * addMarker (
    structure::tracks::MarkerTrack * markerTrack,
    const QString                   &name,
    double                           startTicks);

  /**
   * @brief Adds a tempo event with @p bpm and the curve @p curveType.
   */
  Q_INVOKABLE structure::arrangement::TempoObject * addTempoObject (
    double                            bpm,
    dsp::TempoEventWrapper::CurveType curveType,
    double                            startTicks);

  Q_INVOKABLE structure::arrangement::TimeSignatureObject *
  addTimeSignatureObject (int numerator, int denominator, double startTicks);

  Q_INVOKABLE structure::arrangement::MidiClip *
  addEmptyMidiClip (structure::tracks::TrackLane * lane, double startTicks);

  Q_INVOKABLE structure::arrangement::MidiClip *
              addEmptyMidiClipToClip (structure::scenes::ClipSlot * clipSlot);

  Q_INVOKABLE structure::arrangement::ChordClip *
  addEmptyChordClip (structure::tracks::ChordTrack * track, double startTicks);

  /**
   * @brief Adds a scale object with the scale of a new project (A
   * Aeolian) at @p startTicks.
   */
  Q_INVOKABLE structure::arrangement::ScaleObject *
  addScaleObject (structure::tracks::ChordTrack * track, double startTicks);

  Q_INVOKABLE structure::arrangement::AutomationClip * addEmptyAutomationClip (
    structure::tracks::Track *           track,
    structure::tracks::AutomationTrack * automationTrack,
    double                               startTicks);

  Q_INVOKABLE structure::arrangement::MidiNote * addMidiNote (
    structure::arrangement::MidiClip * clip,
    double                             startTicks,
    int                                pitch);

  Q_INVOKABLE structure::arrangement::AutomationPoint * addAutomationPoint (
    structure::arrangement::AutomationClip * clip,
    double                                   startTicks,
    double                                   value);

  Q_INVOKABLE structure::arrangement::ChordObject * addChordObjectFromFields (
    structure::arrangement::ChordClip * clip,
    double                              startTicks,
    dsp::MusicalNote                    rootNote,
    dsp::ChordType                      chordType,
    dsp::ChordAccent                    chordAccent,
    bool                                hasBass,
    dsp::MusicalNote                    bassNote,
    int                                 inversion);

  /**
   * @brief Adds a chord object with the chord of @p descriptor.
   *
   * Returns null when @p descriptor is null.
   */
  Q_INVOKABLE structure::arrangement::ChordObject *
              addChordObjectFromDescriptor (
                structure::arrangement::ChordClip * clip,
                double                              startTicks,
                dsp::ChordDescriptor *              descriptor);

  /**
   * @brief Sets the chord of each of @p chordObjects to the given
   * fields, as one undo step.
   *
   * Entries that are not chord objects, and null entries, are skipped.
   */
  Q_INVOKABLE void editChordObjectsDescriptor (
    QVariantList     chordObjects,
    dsp::MusicalNote rootNote,
    dsp::ChordType   chordType,
    dsp::ChordAccent chordAccent,
    bool             hasBass,
    dsp::MusicalNote bassNote,
    int              inversion);

Q_SIGNALS:
  /**
   * @brief A request did not apply.
   *
   * @p message states the request and the reason it did not apply.
   */
  void refused (const QString &message);

private:
  /** Logs a request that did not apply and emits refused() for it. */
  void announce_failure (
    std::string_view                   what,
    const operations::OperationReport &report);

  operations::OperationDispatcher &operation_dispatcher_;
};

} // namespace zrythm::frontends::gui
