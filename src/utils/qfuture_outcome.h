// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <exception>

#include "utils/utf8_string.h"

#include <QCoreApplication>
#include <QFuture>
#include <QString>

namespace zrythm::utils
{

/** How a QFuture ended. */
enum class FutureEnd
{
  /** The future ended without an error or a cancel. */
  Succeeded,
  /** The future ended with a stored exception. */
  Failed,
  /** The future was canceled. */
  Canceled,
};

/** How a QFuture ended, with the message of a failure. */
struct FutureOutcome
{
  FutureEnd end{};
  /** The error of a failed future; empty for the other ends. */
  QString error;
};

/**
 * @brief Returns how @p future ended.
 *
 * A stored exception also puts a future into the canceled state, so
 * the exception is read first: waitForFinished() returns at once on
 * an ended future and rethrows the exception.
 *
 * @pre @p future ended.
 */
template <typename T>
[[nodiscard]] FutureOutcome
future_outcome (QFuture<T> &future)
{
  try
    {
      future.waitForFinished ();
    }
  catch (const std::exception &e)
    {
      return {
        .end = FutureEnd::Failed,
        .error = Utf8String::from_utf8_encoded_string (e.what ()).to_qstring (),
      };
    }
  catch (...)
    {
      return {
        .end = FutureEnd::Failed,
        .error = QCoreApplication::tr ("Unknown error"),
      };
    }

  if (future.isCanceled ())
    {
      return { .end = FutureEnd::Canceled, .error{} };
    }
  return { .end = FutureEnd::Succeeded, .error{} };
}

} // namespace zrythm::utils
