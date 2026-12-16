// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <chrono>
#include <span>

#include "utils/iobject_registry.h"

#include <QFuture>
#include <QUuid>

class QObject;

namespace zrythm::plugins
{

/**
 * @brief Processes queued events until none of the given plugins'
 * instantiation is Pending, or the timeout elapses.
 *
 * Plugin instantiation may complete asynchronously (external plugin
 * formats initialize on their own threads/loops); this spins the event
 * loop, excluding user input, so pending instantiations can finish on
 * the main thread. A timeout is logged as a warning and the caller is
 * left to deal with any plugins still pending.
 *
 * @param registry Registry the plugins are registered in.
 * @param plugin_ids IDs of the plugins whose instantiations to wait
 * for. IDs that are not registered are ignored.
 * @param timeout Maximum time to wait.
 */
void
wait_for_plugin_instantiations (
  const utils::IObjectRegistry &registry,
  std::span<const QUuid>        plugin_ids,
  std::chrono::milliseconds     timeout = std::chrono::seconds (30));

/**
 * @brief Processes queued events until no plugin registered in @p
 * registry is Pending, or the timeout elapses.
 *
 * A timeout is logged as a warning and the caller is left to deal with
 * any plugins still pending.
 *
 * @param registry Registry whose plugins are checked.
 * @param timeout Maximum time to wait.
 */
void
wait_for_plugin_instantiations (
  const utils::IObjectRegistry &registry,
  std::chrono::milliseconds     timeout = std::chrono::seconds (30));

/**
 * @brief Returns work that ends when none of the plugins with the IDs
 * @p plugin_ids is Pending any more, or when @p timeout elapsed.
 *
 * Unlike wait_for_plugin_instantiations(), this blocks nothing: the
 * caller goes on running the event loop, and reads the end of the
 * work from the future. The work ends at once when none of the plugins
 * is Pending at the call. A plugin that is not registered in @p
 * registry counts as not pending, also when it is deleted while the
 * work runs. The work needs an event loop on the thread of @p owner. A
 * timeout is logged as a warning, and the caller is left to deal with
 * any plugin still pending.
 *
 * @param registry Registry the plugins are registered in. It must
 * outlive the work.
 * @param plugin_ids IDs of the plugins whose instantiations to wait
 * for.
 * @param owner The object that limits the life of the work: the work
 * ends at the latest when @p owner ends, and @p owner must live on the
 * thread of the call.
 * @param timeout Maximum time to wait.
 * @return The future of the work.
 */
QFuture<void>
wait_for_plugin_instantiations_async (
  const utils::IObjectRegistry &registry,
  std::span<const QUuid>        plugin_ids,
  QObject                      &owner,
  std::chrono::milliseconds     timeout = std::chrono::seconds (30));

} // namespace zrythm::plugins
