// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "frontends/gui/backend/operation_reporter.h"
#include "frontends/gui/backend/parameter_operator.h"
#include "utils/utf8_string.h"

#include "operations/parameter_operations.h"

namespace zrythm::frontends::gui
{

ProcessorParameterOperator::ProcessorParameterOperator (
  operations::OperationDispatcher &operation_dispatcher,
  OperationReporter               &reporter,
  QObject *                        parent)
    : QObject (parent), operation_dispatcher_ (operation_dispatcher),
      reporter_ (reporter)
{
}

QString
ProcessorParameterOperator::setValue (
  dsp::ProcessorParameter * param,
  qreal                     value)
{
  return report_error (
    "Setting the parameter value",
    operation_dispatcher_.invoke (
      operations::parameter_set_value_operation (), param, value));
}

QString
ProcessorParameterOperator::setLiveValue (
  dsp::ProcessorParameter * param,
  qreal                     value)
{
  return report_error (
    "Setting the live parameter value",
    operation_dispatcher_.invoke (
      operations::parameter_set_value_live_operation (), param, value));
}

QString
ProcessorParameterOperator::report_error (
  std::string_view                   what,
  const operations::OperationReport &report)
{
  if (report.applied ())
    return QString ();
  reporter_.log (what, report);
  return utils::Utf8String::from_utf8_encoded_string (report.message)
    .to_qstring ();
}

} // namespace zrythm::frontends::gui
