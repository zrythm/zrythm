// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <utility>

#include "frontends/gui/backend/notification_center.h"
#include "frontends/gui/backend/script_runner.h"
#include "frontends/scripting/script_service.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

#include "operations/operation_dispatcher.h"

namespace zrythm::frontends::gui
{

namespace
{

using frontends::scripting::ScriptOutcome;

/** The severity of the notification that reports @p outcome. */
Notification::Severity
outcome_severity (ScriptOutcome outcome)
{
  switch (outcome)
    {
    case ScriptOutcome::Completed:
      return Notification::Info;
    case ScriptOutcome::Interrupted:
      return Notification::Warning;
    case ScriptOutcome::Failed:
    case ScriptOutcome::NotRead:
      return Notification::Error;
    }
  std::unreachable ();
}

/** The title of the notification that reports @p outcome. */
QString
outcome_title (ScriptOutcome outcome)
{
  switch (outcome)
    {
    case ScriptOutcome::Completed:
      return ScriptRunner::tr ("Script Finished");
    case ScriptOutcome::Failed:
      return ScriptRunner::tr ("Script Failed");
    case ScriptOutcome::Interrupted:
      return ScriptRunner::tr ("Script Stopped");
    case ScriptOutcome::NotRead:
      return ScriptRunner::tr ("Script File Not Read");
    }
  std::unreachable ();
}

} // namespace

ScriptRunner::ScriptRunner (
  frontends::scripting::ScriptService &service,
  NotificationCenter                  &center,
  QObject *                            parent)
    : QObject (parent), service_ (service), center_ (&center)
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
  frontends::scripting::ScriptRunCallback        on_ended)
{
  if (running_)
    {
      if (center_ != nullptr)
        {
          center_->post (
            Notification::Warning, ScriptRunner::tr ("Script Already Running"),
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
  service_.run_file (
    dispatcher, file,
    [guard = QPointer<ScriptRunner> (this), file,
     on_ended = std::move (on_ended)] (
      const frontends::scripting::ScriptRunResult &result) {
      // The runner may be gone when the run ends
      if (guard != nullptr)
        {
          guard->post_outcome (result, file);
        }
      if (on_ended)
        {
          on_ended (result);
        }
      // Last: a handler of runningChanged sees what the callbacks did
      if (guard != nullptr)
        {
          guard->running_ = false;
          Q_EMIT guard->runningChanged ();
        }
    });
}

void
ScriptRunner::post_outcome (
  const frontends::scripting::ScriptRunResult &result,
  const std::filesystem::path                 &file) const
{
  if (center_ != nullptr)
    {
      center_->post (
        outcome_severity (result.outcome), outcome_title (result.outcome),
        utils::Utf8String::from_utf8_encoded_string (result.describe (file))
          .to_qstring ());
    }
}

} // namespace zrythm::frontends::gui
