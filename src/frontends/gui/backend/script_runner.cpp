// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <chrono>
#include <optional>
#include <string>
#include <utility>

#include "frontends/gui/backend/notification_center.h"
#include "frontends/gui/backend/script_runner.h"
#include "frontends/scripting/script_service.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

#include <QTimer>

#include "operations/app_operations.h"
#include "operations/job.h"
#include "operations/operation_dispatcher.h"

namespace zrythm::frontends::gui
{

namespace
{

/**
 * The error report of a run that did not start because the file @p
 * file could not be read, for the reason @p reason.
 */
operations::OperationReport
not_read_report (
  const std::filesystem::path &file,
  const utils::Utf8String     &reason)
{
  return operations::OperationContext::error (
    utils::Utf8String::from_qstring (
      ScriptRunner::tr ("script file '%1' could not be read: %2")
        .arg (
          utils::Utf8String::from_path (file).to_qstring (), reason.to_qstring ()))
      .str ());
}

} // namespace

ScriptRunner::Outcome
ScriptRunner::outcome_of (
  const operations::OperationReport &report,
  const std::filesystem::path       &file)
{
  const auto name =
    utils::Utf8String::from_path (file.filename ()).to_qstring ();
  const auto message =
    utils::Utf8String::from_utf8_encoded_string (report.message).to_qstring ();
  if (report.refused ())
    {
      return {
        .severity = Notification::Warning,
        .title = tr ("Script Not Run"),
        .detail = tr ("script '%1' was not run: %2").arg (name, message)
      };
    }
  if (report.failed ())
    {
      return {
        .severity = Notification::Error,
        .title = tr ("Script Failed"),
        .detail = message
      };
    }
  return {
    .severity = Notification::Info,
    .title = tr ("Script Finished"),
    .detail = tr ("script '%1' ran to its end").arg (name)
  };
}

ScriptRunner::ScriptRunner (NotificationCenter &center, QObject * parent)
    : QObject (parent), center_ (&center)
{
}

QUrl
ScriptRunner::lastScript () const
{
  return last_script_;
}

bool
ScriptRunner::hasLastScript () const
{
  return !last_script_.isEmpty ();
}

bool
ScriptRunner::running () const
{
  return running_;
}

void
ScriptRunner::runFile (
  zrythm::operations::OperationDispatcher * dispatcher,
  const QUrl                               &file)
{
  if (dispatcher == nullptr)
    {
      z_warning (
        "A script needs the operation dispatcher of a session; nothing was run");
      return;
    }
  const auto local_file = utils::Utf8String::from_qurl (file);
  if (local_file.empty ())
    {
      z_warning ("A script needs the URL of a local file; nothing was run");
      return;
    }
  runFile (*dispatcher, local_file.to_path ());
}

void
ScriptRunner::runFile (
  const zrythm::operations::OperationDispatcher &dispatcher,
  const std::filesystem::path                   &file,
  ScriptRunEndCallback                           on_ended)
{
  if (running_)
    {
      if (center_ != nullptr)
        {
          center_->post (
            Notification::Warning, tr ("Script Already Running"),
            tr ("A script is running already; '%1' was not run")
              .arg (utils::Utf8String::from_path (file).to_qstring ()));
        }
      return;
    }

  // The runner is busy from here: a handler of lastScriptChanged may
  // ask for another run
  running_ = true;
  Q_EMIT runningChanged ();
  last_script_ =
    QUrl::fromLocalFile (utils::Utf8String::from_path (file).to_qstring ());
  Q_EMIT lastScriptChanged ();

  // app.run_script takes the source of the script, so the runner reads
  // the file
  auto source = frontends::scripting::read_script_source (file);
  std::optional<Outcome>      outcome;
  operations::OperationReport report;
  if (!source.has_value ())
    {
      report = not_read_report (file, source.error ());
      outcome = Outcome{
        .severity = Notification::Error,
        .title = tr ("Script File Not Read"),
        .detail =
          utils::Utf8String::from_utf8_encoded_string (report.message)
            .to_qstring ()
      };
    }
  else
    {
      report = dispatcher.invoke (
        operations::app_run_script_operation (),
        utils::Utf8String::from_utf8_encoded_string (*source),
        std::optional{ utils::Utf8String::from_path (file.filename ()) });
      // A call that refused carries no job: its report is the end
      if (report.refused () || !report.job.has_value ())
        {
          outcome = outcome_of (report, file);
        }
    }

  if (outcome.has_value ())
    {
      // The report waits for the event loop, like the report of a job.
      // The runner is the context of the timer, so the call ends with it
      QTimer::singleShot (
        std::chrono::milliseconds{ 0 }, this,
        [this, report, ended = std::move (*outcome), on_ended] () mutable {
          end_run (ended, report, std::move (on_ended));
        });
      return;
    }

  // The connection of the wait ends with the runner
  operations::call_when_job_ends (
    dispatcher.environment ().jobs (), report.job->id, *this,
    [this, file, on_ended] (const operations::OperationReport &ended_report) {
      end_run (outcome_of (ended_report, file), ended_report, on_ended);
    });
}

void
ScriptRunner::end_run (
  const Outcome                     &outcome,
  const operations::OperationReport &report,
  ScriptRunEndCallback               on_ended)
{
  if (center_ != nullptr)
    {
      center_->post (outcome.severity, outcome.title, outcome.detail);
    }
  if (on_ended)
    {
      on_ended (report);
    }
  // Last: a handler of runningChanged sees what the callback did
  running_ = false;
  Q_EMIT runningChanged ();
}

} // namespace zrythm::frontends::gui
