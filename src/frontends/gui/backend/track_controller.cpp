// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "utils/format_qt.h"

#include "frontends/gui/backend/operation_reporter.h"
#include "frontends/gui/backend/track_controller.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

#include "operations/operation_dispatcher.h"
#include "operations/track_operations.h"

namespace zrythm::frontends::gui
{
namespace
{

/**
 * Whether an edit of the track can run: the controller holds a track, an
 * operation dispatcher and a reporter. A missing one is logged with @p
 * what, which names the edit.
 */
bool
track_edit_can_run (const TrackController &controller, std::string_view what)
{
  if (
    controller.track () == nullptr || controller.operationDispatcher () == nullptr
    || controller.operationReporter () == nullptr)
    {
      z_warning (
        "{} needs a track, an operation dispatcher and a reporter", what);
      return false;
    }
  return true;
}

} // namespace

void
TrackController::rename (const QString &newName)
{
  if (!track_edit_can_run (*this, "Renaming the track"))
    return;
  const auto report = operation_dispatcher_->invoke (
    operations::track_set_name_operation (), track_,
    utils::Utf8String::from_qstring (newName));
  if (!report.applied ())
    {
      operation_reporter_->log ("Renaming the track", report);
    }
}

void
TrackController::setColor (const QColor &color)
{
  if (!track_edit_can_run (*this, "Setting the track color"))
    return;
  if (!color.isValid ())
    {
      z_warning ("cannot set an invalid track color");
      return;
    }
  const auto report = operation_dispatcher_->invoke (
    operations::track_set_color_operation (), track_, utils::Color (color));
  if (!report.applied ())
    {
      operation_reporter_->log ("Setting the track color", report);
    }
}

void
TrackController::unsetColor ()
{
  if (!track_edit_can_run (*this, "Resetting the track color"))
    return;
  const auto report = operation_dispatcher_->invoke (
    operations::track_unset_color_operation (), track_);
  if (!report.applied ())
    {
      operation_reporter_->log ("Resetting the track color", report);
    }
}

void
TrackController::setComment (const QString &comment)
{
  if (!track_edit_can_run (*this, "Setting the track comment"))
    return;
  const auto report = operation_dispatcher_->invoke (
    operations::track_set_comment_operation (), track_,
    utils::Utf8String::from_qstring (comment));
  if (!report.applied ())
    {
      operation_reporter_->log ("Setting the track comment", report);
    }
}

void
TrackController::setOutputTrack (structure::tracks::Track * destination)
{
  if (!track_edit_can_run (*this, "Changing the routing of the track"))
    return;
  if (destination != nullptr)
    {
      const auto report = operation_dispatcher_->invoke (
        operations::track_route_operation (), track_, destination);
      if (!report.applied ())
        {
          operation_reporter_->log ("Routing the track", report);
        }
      return;
    }
  const auto report = operation_dispatcher_->invoke (
    operations::track_unroute_operation (), track_);
  if (!report.applied ())
    {
      operation_reporter_->log ("Unrouting the track", report);
    }
}

void
TrackController::setTimebase (dsp::Timebase timebase)
{
  if (!track_edit_can_run (*this, "Setting the track timebase"))
    return;
  const auto report = operation_dispatcher_->invoke (
    operations::track_set_timebase_operation (), track_, timebase);
  if (!report.applied ())
    {
      operation_reporter_->log ("Setting the track timebase", report);
    }
}

void
TrackController::addSend (bool isPrefader)
{
  if (!track_edit_can_run (*this, "Adding a channel send"))
    return;
  const auto report = operation_dispatcher_->invoke (
    operations::track_add_send_operation (), track_, isPrefader);
  if (!report.applied ())
    {
      operation_reporter_->log ("Adding a channel send", report);
    }
}

void
TrackController::removeSend (structure::tracks::ChannelSend * send)
{
  if (!track_edit_can_run (*this, "Removing a channel send"))
    return;
  const auto report = operation_dispatcher_->invoke (
    operations::track_remove_send_operation (), track_, send);
  if (!report.applied ())
    {
      operation_reporter_->log ("Removing a channel send", report);
    }
}

void
TrackController::setSendPrefader (
  structure::tracks::ChannelSend * send,
  bool                             isPrefader)
{
  if (!track_edit_can_run (*this, "Changing the tap point of a send"))
    return;
  const auto report = operation_dispatcher_->invoke (
    operations::track_set_send_prefader_operation (), send, isPrefader);
  if (!report.applied ())
    {
      operation_reporter_->log ("Changing the tap point of a send", report);
    }
}

void
TrackController::setSendTargetTrack (
  structure::tracks::ChannelSend * send,
  structure::tracks::Track *       destination)
{
  if (!track_edit_can_run (*this, "Changing the destination of a send"))
    return;
  if (send == nullptr)
    {
      z_warning ("Changing the destination of a send needs a send");
      return;
    }
  if (destination != nullptr)
    {
      const auto report = operation_dispatcher_->invoke (
        operations::track_set_send_target_track_operation (), track_, send,
        destination);
      if (!report.applied ())
        {
          operation_reporter_->log ("Pointing a send at a track", report);
        }
      return;
    }
  const auto report = operation_dispatcher_->invoke (
    operations::track_clear_send_target_operation (), track_, send);
  if (!report.applied ())
    {
      operation_reporter_->log ("Clearing a send destination", report);
    }
}

void
TrackController::setSendTargetPort (
  structure::tracks::ChannelSend * send,
  dsp::AudioPort *                 destination)
{
  if (!track_edit_can_run (*this, "Changing the destination of a send"))
    return;
  if (send == nullptr)
    {
      z_warning ("Changing the destination of a send needs a send");
      return;
    }
  if (destination != nullptr)
    {
      const auto report = operation_dispatcher_->invoke (
        operations::track_set_send_target_port_operation (), track_, send,
        destination);
      if (!report.applied ())
        {
          operation_reporter_->log ("Pointing a send at a port", report);
        }
      return;
    }
  const auto report = operation_dispatcher_->invoke (
    operations::track_clear_send_target_operation (), track_, send);
  if (!report.applied ())
    {
      operation_reporter_->log ("Clearing a send destination", report);
    }
}
} // namespace zrythm::frontends::gui
