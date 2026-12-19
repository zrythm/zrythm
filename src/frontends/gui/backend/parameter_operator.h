// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <string_view>

#include "dsp/parameter.h"

#include <QtQmlIntegration/qqmlintegration.h>

#include "operations/operation.h"
#include "operations/operation_dispatcher.h"

namespace zrythm::frontends::gui
{

class OperationReporter;

/**
 * @brief Writes the values of processor parameters through the
 * parameter.set_value and parameter.set_value_live operations.
 *
 * setValue pushes an undoable edit and refuses parameters outside the
 * project registry. setLiveValue applies live, non-undoable state and
 * accepts parameters from the project and application scopes. A call
 * that did not apply is logged through the reporter.
 */
class ProcessorParameterOperator : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE ("")

public:
  explicit ProcessorParameterOperator (
    operations::OperationDispatcher &operation_dispatcher,
    OperationReporter               &reporter,
    QObject *                        parent = nullptr);

  /**
   * @brief Pushes an undoable edit of @p param's base value.
   *
   * Consecutive edits of the same parameter within a short window merge
   * into a single undo step, so a control drag undoes as one action.
   * Setting the current value elides.
   *
   * @param value New base value in the normalized 0.0-1.0 range.
   * @return Empty string on success, otherwise the refusal reason.
   */
  Q_INVOKABLE QString setValue (dsp::ProcessorParameter * param, qreal value);

  /**
   * @brief Applies @p param's base value as live, non-undoable state.
   *
   * The change applies immediately and never appears on the undo
   * stack; it suits runtime control rather than document edits.
   *
   * @param value New base value in the normalized 0.0-1.0 range.
   * @return Empty string on success, otherwise the refusal reason.
   */
  Q_INVOKABLE QString
  setLiveValue (dsp::ProcessorParameter * param, qreal value);

private:
  /** Logs the report of the call @p what, which did not apply, and
   * returns its message. */
  QString
  report_error (std::string_view what, const operations::OperationReport &report);

  operations::OperationDispatcher &operation_dispatcher_;
  OperationReporter               &reporter_;
};
} // namespace zrythm::frontends::gui
