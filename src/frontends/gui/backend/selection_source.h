// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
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
 * itself. A scope answers with the selected objects of all its models,
 * each object once, in the order the models joined. The kind name of
 * an object is its type in lowercase snake_case, for example
 * "midi_clip", "track" or "plugin".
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
   * of the model from then on.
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
   * Removes @p model from @p scope. A scope value outside the
   * enumeration is refused with a warning.
   */
  Q_INVOKABLE void
  removeModel (operations::SelectionScope scope, QItemSelectionModel * model);

  /**
   * The selected objects of @p scope, each as its registry UUID and
   * kind name: the objects of each model top to bottom, in the order
   * the models joined the scope.
   *
   * A scope without a model returns no items.
   */
  [[nodiscard]] std::vector<operations::ObjectRef>
  selected_items (operations::SelectionScope scope) const;

private:
  /** The selection models of each scope, in the order they joined. */
  std::array<
    std::vector<QItemSelectionModel *>,
    operations::kSelectionScopes.size ()>
    models_;
};

} // namespace zrythm::frontends::gui
