// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <cstddef>
#include <vector>

#include <QItemSelectionModel>
#include <QObject>
#include <QtQmlIntegration/qqmlintegration.h>

#include "operations/operation_environment.h"

namespace zrythm::frontends::gui
{

/**
 * The objects the views of a session hold selected, by selection
 * scope.
 *
 * A view adds its selection model under its scope when it appears and
 * removes it when it goes away; a destroyed model leaves its scope by
 * itself. A scope keeps one selection: when one of its models selects
 * something or joins with a selection, its other models lose their
 * selection. A scope answers with the selected objects of the model
 * that holds its selection, top to bottom. The kind name of an object
 * is its type in lowercase snake_case, for example "midi_clip",
 * "track" or "plugin".
 */
class SelectionSource : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE ("A selection source belongs to a session.")

public:
  explicit SelectionSource (QObject * parent = nullptr);

  /**
   * Adds @p model to @p scope, which answers with the selected objects
   * of the model from then on. A model that joins with a selection
   * keeps it, and the other models of the scope lose their selection.
   *
   * A model the scope holds already is left as it is. A scope value
   * outside the enumeration, a null model, and a model that is not of
   * the type the scope reads are refused with a warning.
   *
   * The type is a UnifiedProxyModel in the timeline and editor scopes,
   * a TrackCollection in the track scope, and a PluginGroup in the
   * plugin scope.
   */
  Q_INVOKABLE void
  addModel (operations::SelectionScope scope, QItemSelectionModel * model);

  /**
   * Removes @p model from @p scope. The scope answers without the
   * model from then on, and a later selection of the model leaves the
   * scope alone. A scope value outside the enumeration is refused
   * with a warning.
   */
  Q_INVOKABLE void
  removeModel (operations::SelectionScope scope, QItemSelectionModel * model);

  /**
   * The selected objects of @p scope, each as its registry UUID and
   * kind name: the objects of the model that holds the selection of
   * the scope, top to bottom.
   *
   * A scope without a selection returns no items.
   */
  [[nodiscard]] std::vector<operations::ObjectRef>
  selected_items (operations::SelectionScope scope) const;

private:
  /**
   * Clears the selection of the other models of the scope at @p
   * scope_index when @p model is of the scope and holds a selection.
   */
  void
  keep_one_selection (std::size_t scope_index, const QItemSelectionModel &model);

  /** The selection models of each scope, in the order they joined. */
  std::array<
    std::vector<QItemSelectionModel *>,
    operations::kSelectionScopes.size ()>
    models_;

  // set while the other models of a scope are cleared: each of them
  // reports the loss of its own selection
  bool keeping_one_selection_{};
};

} // namespace zrythm::frontends::gui
