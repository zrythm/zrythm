// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQml.Models
import ZrythmGui

/// Reports the selection model of one view to the selection source of
/// its session, under one scope. The model joins the scope when this
/// object is created and leaves it when this object is destroyed.
QtObject {
  id: root

  /// The selection model of the view.
  required property ItemSelectionModel model
  /// The scope of the view, a value of the SelectionScope enumeration.
  required property int scope
  /// The selection source of the session that owns the view.
  required property SelectionSource source

  Component.onCompleted: root.source.addModel(root.scope, root.model)

  Component.onDestruction: {
    // The session can be destroyed already when one of its last views is destroyed
    root.source?.removeModel(root.scope, root.model)
  }
}
