// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "frontends/gui/qquick/item_visibility_tracker.h"

#include <QEvent>

namespace zrythm::frontends::gui::qquick
{

ItemVisibilityTracker::ItemVisibilityTracker (QObject * parent)
    : QObject (parent)
{
}

ItemVisibilityTracker::~ItemVisibilityTracker ()
{
  if (window_ != nullptr)
    window_->removeEventFilter (this);
}

QQuickItem *
ItemVisibilityTracker::item () const
{
  return item_;
}

void
ItemVisibilityTracker::setItem (QQuickItem * item)
{
  if (item_ == item)
    return;

  clear_watched_connections ();
  if (item_ != nullptr)
    {
      QObject::disconnect (item_, nullptr, this, nullptr);
      item_.clear ();
    }

  item_ = item;
  if (item_ != nullptr)
    {
      connect (
        item_, &QQuickItem::windowChanged, this,
        [this] (QQuickWindow * window) { track_window (window); });
      connect (item_, &QObject::destroyed, this, [this] () {
        item_.clear ();
        track_window (nullptr);
        watch_chain ();
        Q_EMIT itemChanged ();
      });
      track_window (item_->window ());
    }
  else
    {
      track_window (nullptr);
    }

  watch_chain ();
  Q_EMIT itemChanged ();
}

bool
ItemVisibilityTracker::active () const
{
  return active_;
}

bool
ItemVisibilityTracker::eventFilter (QObject * watched, QEvent * event)
{
  if (watched == window_ && event->type () == QEvent::Expose)
    update_active ();
  return QObject::eventFilter (watched, event);
}

void
ItemVisibilityTracker::watch_chain ()
{
  clear_watched_connections ();
  for (
    QQuickItem * watched = item_.data (); watched != nullptr;
    watched = watched->parentItem ())
    {
      const auto on_change = [this] () { update_active (); };
      watched_connections_.push_back (
        connect (watched, &QQuickItem::visibleChanged, this, on_change));
      watched_connections_.push_back (
        connect (watched, &QQuickItem::xChanged, this, on_change));
      watched_connections_.push_back (
        connect (watched, &QQuickItem::yChanged, this, on_change));
      watched_connections_.push_back (
        connect (watched, &QQuickItem::widthChanged, this, on_change));
      watched_connections_.push_back (
        connect (watched, &QQuickItem::heightChanged, this, on_change));
      watched_connections_.push_back (
        connect (watched, &QQuickItem::scaleChanged, this, on_change));
      watched_connections_.push_back (
        connect (watched, &QQuickItem::rotationChanged, this, on_change));
      watched_connections_.push_back (connect (
        watched, &QQuickItem::transformOriginChanged, this, on_change));
      watched_connections_.push_back (
        connect (watched, &QQuickItem::clipChanged, this, on_change));
      watched_connections_.push_back (
        connect (watched, &QQuickItem::parentChanged, this, [this] () {
          watch_chain ();
        }));
    }
  update_active ();
}

void
ItemVisibilityTracker::clear_watched_connections ()
{
  while (!watched_connections_.empty ())
    {
      QObject::disconnect (watched_connections_.back ());
      watched_connections_.pop_back ();
    }
}

void
ItemVisibilityTracker::track_window (QQuickWindow * window)
{
  if (window_ == window)
    return;
  if (window_ != nullptr)
    {
      window_->removeEventFilter (this);
      QObject::disconnect (window_, &QWindow::windowStateChanged, this, nullptr);
      QObject::disconnect (window_, &QWindow::widthChanged, this, nullptr);
      QObject::disconnect (window_, &QWindow::heightChanged, this, nullptr);
    }
  window_ = window;
  if (window_ != nullptr)
    {
      window_->installEventFilter (this);
      connect (window_, &QWindow::windowStateChanged, this, [this] () {
        update_active ();
      });
      connect (window_, &QWindow::widthChanged, this, [this] () {
        update_active ();
      });
      connect (window_, &QWindow::heightChanged, this, [this] () {
        update_active ();
      });
    }
  update_active ();
}

void
ItemVisibilityTracker::update_active ()
{
  const bool active = is_item_on_screen ();
  if (active == active_)
    return;
  active_ = active;
  Q_EMIT activeChanged ();
}

bool
ItemVisibilityTracker::is_item_on_screen () const
{
  if (
    item_ == nullptr || window_ == nullptr || !item_->isVisible ()
    || !window_->isExposed () || window_->visibility () == QWindow::Minimized)
    return false;
  if (item_->width () <= 0 || item_->height () <= 0)
    return false;

  QRectF visible_rect =
    item_->mapRectToScene (QRectF (0, 0, item_->width (), item_->height ()));
  for (
    const QQuickItem * ancestor = item_->parentItem ();
    ancestor != nullptr && !visible_rect.isEmpty ();
    ancestor = ancestor->parentItem ())
    {
      if (!ancestor->clip ())
        continue;
      visible_rect = visible_rect.intersected (ancestor->mapRectToScene (
        QRectF (0, 0, ancestor->width (), ancestor->height ())));
    }
  if (visible_rect.isEmpty ())
    return false;

  if (const auto * content = window_->contentItem (); content != nullptr)
    {
      visible_rect = visible_rect.intersected (content->mapRectToScene (
        QRectF (0, 0, content->width (), content->height ())));
    }
  return !visible_rect.isEmpty ();
}
}
