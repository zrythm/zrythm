// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

// Puts three named changes in the undo history, so that the menu of the
// Undo button lists them.
const listed0 = zrythm.track.list();
if (listed0.status !== "applied")
  throw new Error(listed0.message);

const begun1 = zrythm.transaction.begin({ label: "Add Audio Track" });
if (begun1.status !== "applied")
  throw new Error(begun1.message);
const added1 = zrythm.track.add({ type: "Audio" }, listed0.revision_after);
if (added1.status !== "applied")
  throw new Error(added1.message);
const ended1 = zrythm.transaction.commit({ id: begun1.result.id });
if (ended1.status !== "applied")
  throw new Error(ended1.message);

const listed1 = zrythm.track.list();
if (listed1.status !== "applied")
  throw new Error(listed1.message);
const audio = listed1.result.items.find(item => item.name === "Audio");
if (audio === undefined)
  throw new Error("the audio track was not listed");

const begun2 = zrythm.transaction.begin({ label: "Rename Track" });
if (begun2.status !== "applied")
  throw new Error(begun2.message);
const renamed = zrythm.track.set_name(
  { track: audio.uuid, new_name: "Vocals" }, listed1.revision_after);
if (renamed.status !== "applied")
  throw new Error(renamed.message);
const ended2 = zrythm.transaction.commit({ id: begun2.result.id });
if (ended2.status !== "applied")
  throw new Error(ended2.message);

const listed2 = zrythm.track.list();
if (listed2.status !== "applied")
  throw new Error(listed2.message);
const begun3 = zrythm.transaction.begin({ label: "Add MIDI Track" });
if (begun3.status !== "applied")
  throw new Error(begun3.message);
const added3 = zrythm.track.add({ type: "Midi" }, listed2.revision_after);
if (added3.status !== "applied")
  throw new Error(added3.message);
const ended3 = zrythm.transaction.commit({ id: begun3.result.id });
if (ended3.status !== "applied")
  throw new Error(ended3.message);
