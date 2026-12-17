// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import QtTest
import Zrythm

TestCase {
  id: test

  name: "ChordSelectorDialog"
  height: 640
  visible: true
  when: windowShown
  width: 880

  Component {
    id: dialogComponent

    ChordSelectorDialog {
    }
  }

  Component {
    id: descriptorComponent

    ChordDescriptor {
      chordAccent: MusicalScale.ChordAccent.Seventh
      chordType: MusicalScale.ChordType.Minor
      inversion: 2
      rootNote: MusicalScale.MusicalNote.A
    }
  }

  function makeDialog(): ChordSelectorDialog {
    const dialog = createTemporaryObject(dialogComponent, test, {});
    verify(dialog);
    return dialog;
  }

  function test_inversion_stays_within_the_range_of_the_accent() {
    const dialog = makeDialog();

    // a triad takes -2 to 2
    dialog._requestedInversion = 3;
    tryCompare(dialog, "tempInversion", 2);
    dialog._requestedInversion = -3;
    tryCompare(dialog, "tempInversion", -2);

    // a seventh chord takes -3 to 3
    dialog.tempChordAccent = MusicalScale.ChordAccent.Seventh;
    dialog._requestedInversion = 3;
    tryCompare(dialog, "tempInversion", 3);

    // back to a triad the inversion comes back into range
    dialog.tempChordAccent = MusicalScale.ChordAccent.None;
    tryCompare(dialog, "tempInversion", 2);
  }

  function test_inversion_buttons_stop_at_the_range() {
    const dialog = makeDialog();
    const down = findChild(dialog, "inversionDownButton");
    const up = findChild(dialog, "inversionUpButton");
    verify(down);
    verify(up);

    // a triad takes -2 to 2
    tryCompare(dialog._auditionDesc, "maxInversion", 2);
    tryCompare(up, "enabled", true);
    tryCompare(down, "enabled", true);

    dialog._requestedInversion = 2;
    tryCompare(up, "enabled", false);
    tryCompare(down, "enabled", true);

    dialog._requestedInversion = -2;
    tryCompare(up, "enabled", true);
    tryCompare(down, "enabled", false);

    // a seventh chord takes a third inversion
    dialog.tempChordAccent = MusicalScale.ChordAccent.Seventh;
    dialog._requestedInversion = 3;
    tryCompare(dialog, "tempInversion", 3);
    tryCompare(up, "enabled", false);
    tryCompare(down, "enabled", true);
  }

  function test_apply_from_descriptor_takes_the_chord() {
    const dialog = makeDialog();
    const descriptor = createTemporaryObject(descriptorComponent, test, {});
    verify(descriptor);

    dialog.applyFromDescriptor(descriptor);
    compare(dialog.tempRootNote, MusicalScale.MusicalNote.A);
    compare(dialog.tempChordType, MusicalScale.ChordType.Minor);
    compare(dialog.tempChordAccent, MusicalScale.ChordAccent.Seventh);
    tryCompare(dialog, "tempInversion", 2);
  }
}
