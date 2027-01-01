// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

// Adds a tempo change at bar 5 and moves the playhead to it, so that the
// tempo readout shows that tempo and the dot that marks it.
const listed = zrythm.tempo.list();
if (listed.status !== "applied")
  throw new Error(listed.message);
const added = zrythm.tempo.add(
  { ticks: 15360, bpm: 140, curve_type: "Constant" }, listed.revision_after);
if (added.status !== "applied")
  throw new Error(added.message);
const moved = zrythm.transport.set_playhead_position(
  { ticks: 15360, set_cue_point: false });
if (moved.status !== "applied")
  throw new Error(moved.message);
