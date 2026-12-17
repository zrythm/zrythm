// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <vector>

#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::frontends::gui::qquick
{

/**
 * @brief Tracks whether an item is visible on screen.
 *
 * An item is active while it and its ancestors are visible and its
 * window is exposed and not minimized. The part of the item's rectangle
 * that remains after clipping by its ancestors and the window must have
 * a positive size.
 */
class ItemVisibilityTracker : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  Q_PROPERTY (
    QQuickItem * item READ item WRITE setItem NOTIFY itemChanged REQUIRED)
  Q_PROPERTY (bool active READ active NOTIFY activeChanged)

public:
  explicit ItemVisibilityTracker (QObject * parent = nullptr);
  ~ItemVisibilityTracker () override;

  QQuickItem *  item () const;
  void          setItem (QQuickItem * item);
  Q_SIGNAL void itemChanged ();

  bool          active () const;
  Q_SIGNAL void activeChanged ();

protected:
  bool eventFilter (QObject * watched, QEvent * event) override;

private:
  void watch_chain ();
  void clear_watched_connections ();
  void track_window (QQuickWindow * window);
  void update_active ();
  bool is_item_on_screen () const;

  QPointer<QQuickItem>                 item_;
  QPointer<QQuickWindow>               window_;
  std::vector<QMetaObject::Connection> watched_connections_;
  bool                                 active_ = false;
};
}
