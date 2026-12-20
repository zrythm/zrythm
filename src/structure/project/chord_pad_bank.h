// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "dsp/chord_descriptor.h"
#include "dsp/chord_pad_table.h"
#include "dsp/chord_preset.h"
#include "dsp/musical_scale.h"
#include "utils/midi.h"
#include "utils/qt.h"

#include <QAbstractListModel>
#include <QtQmlIntegration/qqmlintegration.h>

#include <nlohmann/json_fwd.hpp>

using namespace std::string_view_literals;

namespace zrythm::structure::project
{

/**
 * @brief A list model of chord descriptors for the chord pad panel.
 *
 * Provides a variable-length collection of ChordDescriptors that can be
 * used for auditioning, MIDI expansion, and composition shortcuts.
 * Owned by ProjectUiState and serialized as UI state.
 *
 * QML accesses individual chords via the `chordDescriptor` role.
 */
class ChordPadBank : public QAbstractListModel
{
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE ("")

public:
  /** MIDI note number of the first chord pad that a MIDI note triggers (C3). */
  static constexpr midi_byte_t kBasePadNote = dsp::ChordPadTable::kBasePadNote;

  /**
   * @brief Number of chord pads that MIDI notes trigger.
   *
   * The chord list itself (@ref chords_) is variable-length; this is the
   * fixed size of the chord pad table and the range of MIDI notes
   * ([@ref kBasePadNote, @ref kBasePadNote + @ref kTriggerablePadCount))
   * that map onto it.
   */
  static constexpr int kTriggerablePadCount =
    dsp::ChordPadTable::kTriggerablePadCount;

  enum Roles
  {
    ChordDescriptorRole = Qt::UserRole + 1,
  };

  explicit ChordPadBank (QObject * parent = nullptr);

  // ========================================================================
  // QAbstractListModel interface
  // ========================================================================

  QHash<int, QByteArray> roleNames () const override;
  int      rowCount (const QModelIndex &parent = {}) const override;
  QVariant data (const QModelIndex &index, int role) const override;

  // ========================================================================
  // QML Interface
  // ========================================================================

  void addChord (
    dsp::MusicalNote                root,
    dsp::ChordType                  type,
    dsp::ChordAccent                accent = dsp::ChordAccent::None,
    int                             inversion = 0,
    std::optional<dsp::MusicalNote> bass = std::nullopt);

  void insertChord (
    int                             index,
    dsp::MusicalNote                root,
    dsp::ChordType                  type,
    dsp::ChordAccent                accent = dsp::ChordAccent::None,
    int                             inversion = 0,
    std::optional<dsp::MusicalNote> bass = std::nullopt);

  void removeChord (int index);

  void moveChord (int from, int to);

  void transposeChords (bool up);

  void applyPresetFromScale (
    dsp::MusicalScale::ScaleType scale,
    dsp::MusicalNote             root_note);

  void applyPreset (ChordPreset * preset);

  void apply_preset (const ChordPreset &preset);

  // ========================================================================

  /**
   * @brief The notes that the chord pads play when MIDI notes trigger them.
   *
   * Slot i holds the notes of the chord at row i, if any. The reference
   * stays valid for the lifetime of the bank and is to be read on the main
   * thread.
   */
  const dsp::ChordPadTable &pad_table () const { return pad_table_; }

  /** Emitted on the main thread when the chord pad table changed. */
  Q_SIGNAL void padTableChanged (const dsp::ChordPadTable &table);

  /**
   * @brief Returns the chord descriptor for the pad triggered by the given
   * MIDI note number, or nullptr if the note is outside the trigger range or
   * the pad has no chord.
   *
   * @see pad_table()
   */
  dsp::ChordDescriptor * chord_for_note (midi_byte_t note_number);

  Q_INVOKABLE dsp::ChordDescriptor * chordAt (int index);

  friend void to_json (nlohmann::json &j, const ChordPadBank &bank);
  friend void from_json (const nlohmann::json &j, ChordPadBank &bank);

private:
  static constexpr auto kChordsKey = "chords"sv;

  /** Brings the chord pad table in line with the chords and emits
   * padTableChanged(). */
  void publish_pad_table ();

  void connect_chord_signals ();
  void connect_chord_signal (int index);

  std::vector<zrythm::utils::QObjectUniquePtr<dsp::ChordDescriptor>> chords_;

  dsp::ChordPadTable pad_table_;
};

}
