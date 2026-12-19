// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "dsp/port.h"
#include "frontends/gui/backend/operation_reporter.h"
#include "frontends/gui/backend/port_connection_controller.h"
#include "utils/utf8_string.h"

#include "operations/port_connection_operations.h"

namespace zrythm::frontends::gui
{

PortConnectionController::PortConnectionController (
  operations::OperationDispatcher &operation_dispatcher,
  OperationReporter               &reporter,
  QObject *                        parent)
    : QObject (parent), operation_dispatcher_ (operation_dispatcher),
      reporter_ (reporter)
{
}

std::expected<dsp::Port *, QString>
PortConnectionController::find_port (const QString &uuid_string) const
{
  const auto resolved = operations::resolve_registry_object<dsp::Port> (
    operation_dispatcher_.environment ().object_registry (),
    utils::Utf8String::from_qstring (uuid_string).view (), "port");
  if (!resolved.has_value ())
    {
      return std::unexpected (
        utils::Utf8String::from_utf8_encoded_string (resolved.error ().reason)
          .to_qstring ());
    }
  return resolved.value ();
}

QString
PortConnectionController::connectPorts (
  const QString &sourcePortUuid,
  const QString &destinationPortUuid)
{
  const auto source = find_port (sourcePortUuid);
  if (!source.has_value ())
    return source.error ();
  const auto destination = find_port (destinationPortUuid);
  if (!destination.has_value ())
    return destination.error ();
  return error_text (
    "Connecting the ports",
    operation_dispatcher_.invoke (
      operations::port_connect_operation (), source.value (),
      destination.value ()));
}

QString
PortConnectionController::disconnectPorts (
  const QString &sourcePortUuid,
  const QString &destinationPortUuid)
{
  const auto source = find_port (sourcePortUuid);
  if (!source.has_value ())
    return source.error ();
  const auto destination = find_port (destinationPortUuid);
  if (!destination.has_value ())
    return destination.error ();
  return error_text (
    "Disconnecting the ports",
    operation_dispatcher_.invoke (
      operations::port_disconnect_operation (), source.value (),
      destination.value ()));
}

QString
PortConnectionController::setConnectionMultiplier (
  const QString &sourcePortUuid,
  const QString &destinationPortUuid,
  qreal          multiplier)
{
  const auto source = find_port (sourcePortUuid);
  if (!source.has_value ())
    return source.error ();
  const auto destination = find_port (destinationPortUuid);
  if (!destination.has_value ())
    return destination.error ();
  return error_text (
    "Setting the connection strength",
    operation_dispatcher_.invoke (
      operations::port_set_connection_multiplier_operation (), source.value (),
      destination.value (), multiplier));
}

QString
PortConnectionController::setConnectionEnabled (
  const QString &sourcePortUuid,
  const QString &destinationPortUuid,
  bool           enabled)
{
  const auto source = find_port (sourcePortUuid);
  if (!source.has_value ())
    return source.error ();
  const auto destination = find_port (destinationPortUuid);
  if (!destination.has_value ())
    return destination.error ();
  return error_text (
    "Setting the connection enabled state",
    operation_dispatcher_.invoke (
      operations::port_set_connection_enabled_operation (), source.value (),
      destination.value (), enabled));
}

QString
PortConnectionController::error_text (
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
