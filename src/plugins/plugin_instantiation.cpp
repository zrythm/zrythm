// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <chrono>
#include <memory>
#include <ranges>
#include <utility>
#include <vector>

#include "plugins/plugin.h"
#include "plugins/plugin_instantiation.h"
#include "utils/logger.h"
#include "utils/qt.h"

#include <QCoreApplication>
#include <QMetaObject>
#include <QObject>
#include <QPromise>
#include <QThread>
#include <QTimer>

namespace zrythm::plugins
{

namespace
{

// Processes queued events (excluding user input) while @p has_pending
// reports work left, up to @p timeout; a timeout is logged as a warning
template <typename PendingCheck>
void
process_events_while_pending (
  PendingCheck              has_pending,
  std::chrono::milliseconds timeout)
{
  const auto deadline = std::chrono::steady_clock::now () + timeout;

  while (has_pending ())
    {
      if (std::chrono::steady_clock::now () >= deadline)
        {
          z_warning (
            "Timed out waiting for plugin instantiations after {} "
            "seconds",
            std::chrono::duration_cast<std::chrono::seconds> (timeout).count ());
          return;
        }
      QCoreApplication::processEvents (QEventLoop::ExcludeUserInputEvents);
      QThread::msleep (1);
    }
}

/** Whether a plugin with the UUID @p id is registered and Pending. */
bool
is_pending (const utils::IObjectRegistry &registry, const QUuid &id)
{
  const auto * plugin = qobject_cast<Plugin *> (registry.find_by_raw_uuid (id));
  return plugin != nullptr
         && plugin->instantiationStatus () == Plugin::InstantiationStatus::Pending;
}

/** The state of the work wait_for_plugin_instantiations_async() returns. */
struct InstantiationWait
{
  InstantiationWait (
    const utils::IObjectRegistry &registry,
    std::span<const QUuid>        plugin_ids)
      : registry_ (registry), plugin_ids_ (plugin_ids.begin (), plugin_ids.end ())
  {
    promise_.start ();
  }

  /** Ends the work once. */
  void finish ()
  {
    if (ended_)
      return;
    ended_ = true;
    if (timer_ != nullptr)
      timer_->stop ();
    for (auto &connection : connections_)
      {
        QObject::disconnect (connection);
      }
    connections_.clear ();
    promise_.finish ();
  }

  /**
   * Ends the work once and deletes the timer after the current signal
   * emission ends.
   */
  void finish_and_release_timer ()
  {
    if (ended_)
      return;
    finish ();
    if (auto * timer = timer_.release ())
      timer->deleteLater ();
  }

  ~InstantiationWait ()
  {
    if (!ended_)
      promise_.finish ();
  }

  const utils::IObjectRegistry        &registry_;
  std::vector<QUuid>                   plugin_ids_;
  QPromise<void>                       promise_;
  utils::QObjectUniquePtr<QTimer>      timer_;
  std::vector<QMetaObject::Connection> connections_;
  bool                                 ended_{};
};

/** Ends @p wait when none of its plugins is Pending any longer. */
void
finish_when_none_pending (const std::shared_ptr<InstantiationWait> &wait)
{
  if (wait->ended_)
    return;
  const bool pending = std::ranges::any_of (
    wait->plugin_ids_, [&registry = wait->registry_] (const QUuid &id) {
      return is_pending (registry, id);
    });
  if (!pending)
    wait->finish_and_release_timer ();
}

} // namespace

void
wait_for_plugin_instantiations (
  const utils::IObjectRegistry &registry,
  std::span<const QUuid>        plugin_ids,
  std::chrono::milliseconds     timeout)
{
  process_events_while_pending (
    [&registry, plugin_ids] () {
      return std::ranges::any_of (plugin_ids, [&registry] (const QUuid &id) {
        return is_pending (registry, id);
      });
    },
    timeout);
}

void
wait_for_plugin_instantiations (
  const utils::IObjectRegistry &registry,
  std::chrono::milliseconds     timeout)
{
  process_events_while_pending (
    [&registry] () {
      bool has_pending = false;
      registry.for_each_matching<Plugin> ([&] (const auto &plugin) {
        if (
          plugin.instantiationStatus () == Plugin::InstantiationStatus::Pending)
          has_pending = true;
      });
      return has_pending;
    },
    timeout);
}

QFuture<void>
wait_for_plugin_instantiations_async (
  const utils::IObjectRegistry &registry,
  std::span<const QUuid>        plugin_ids,
  QObject                      &owner,
  std::chrono::milliseconds     timeout)
{
  auto wait = std::make_shared<InstantiationWait> (registry, plugin_ids);
  auto future = wait->promise_.future ();

  const bool pending_at_call =
    std::ranges::any_of (plugin_ids, [&registry] (const QUuid &id) {
      return is_pending (registry, id);
    });
  if (!pending_at_call)
    {
      wait->finish ();
      return future;
    }

  wait->timer_ = utils::make_qobject_unique<QTimer> (&owner);
  wait->timer_->setSingleShot (true);

  for (const auto &id : plugin_ids)
    {
      auto * plugin = qobject_cast<Plugin *> (registry.find_by_raw_uuid (id));
      if (plugin == nullptr)
        continue;
      // The signal is emitted after the status changes, and the queued
      // check runs after the emission returned
      wait->connections_.push_back (
        QObject::connect (
          plugin, &Plugin::instantiationStatusChanged, &owner,
          [wait] { finish_when_none_pending (wait); }, Qt::QueuedConnection));
      wait->connections_.push_back (
        QObject::connect (
          plugin, &QObject::destroyed, &owner,
          [wait] { finish_when_none_pending (wait); }, Qt::QueuedConnection));
    }
  wait->connections_.push_back (
    QObject::connect (wait->timer_.get (), &QTimer::timeout, &owner, [wait] {
      z_warning ("Timed out waiting for plugin instantiations");
      wait->finish_and_release_timer ();
    }));
  // The work ends when its owner ends, which also deletes the timer
  wait->connections_.push_back (
    QObject::connect (&owner, &QObject::destroyed, &owner, [wait] {
      wait->finish ();
    }));
  wait->timer_->start (timeout);
  finish_when_none_pending (wait);
  return future;
}

} // namespace zrythm::plugins
