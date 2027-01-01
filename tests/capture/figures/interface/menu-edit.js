// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

// Puts one named change in the undo history, so that the Edit menu
// names it next to Undo.
const listed = zrythm.track.list();
if (listed.status !== "applied")
  throw new Error(listed.message);
const begun = zrythm.transaction.begin({ label: "Add Audio Track" });
if (begun.status !== "applied")
  throw new Error(begun.message);
const added = zrythm.track.add({ type: "Audio" }, listed.revision_after);
if (added.status !== "applied")
  throw new Error(added.message);
const ended = zrythm.transaction.commit({ id: begun.result.id });
if (ended.status !== "applied")
  throw new Error(ended.message);
