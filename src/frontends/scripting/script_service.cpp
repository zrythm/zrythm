// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <utility>

#include "frontends/scripting/registry_bridge.h"
#include "frontends/scripting/script_service.h"
#include "frontends/scripting/script_watchdog.h"
#include "utils/exceptions.h"
#include "utils/io_utils.h"
#include "utils/utf8_string.h"

#include <QByteArray>
#include <QJSEngine>
#include <QObject>
#include <QString>

#include "operations/operation_dispatcher.h"
#include "operations/param_types.h"

namespace zrythm::frontends::scripting
{

struct ScriptService::Impl
{
  ScriptWatchdog watchdog;
};

ScriptService::ScriptService () : impl_ (std::make_unique<Impl> ()) { }

ScriptService::~ScriptService () = default;

void
ScriptService::set_timeout (std::chrono::milliseconds timeout)
{
  impl_->watchdog.set_timeout (timeout);
}

std::chrono::milliseconds
ScriptService::timeout () const
{
  return impl_->watchdog.timeout ();
}

std::string
ScriptRunResult::describe (const std::filesystem::path &file) const
{
  const auto name = utils::Utf8String::from_path (file).to_qstring ();
  const auto text =
    utils::Utf8String::from_utf8_encoded_string (message).to_qstring ();
  QString sentence;
  switch (outcome)
    {
    case ScriptOutcome::Completed:
      sentence = QObject::tr ("script '%1' ran to its end").arg (name);
      break;
    case ScriptOutcome::Failed:
      sentence =
        line > 0
          ? QObject::tr ("script '%1' failed at line %2: %3")
              .arg (name, QString::number (line), text)
          : QObject::tr ("script '%1' failed: %2").arg (name, text);
      break;
    case ScriptOutcome::Interrupted:
      sentence = QObject::tr ("script '%1' was stopped: %2").arg (name, text);
      break;
    case ScriptOutcome::NotRead:
      sentence =
        QObject::tr ("script file '%1' could not be read: %2").arg (name, text);
      break;
    }
  return utils::Utf8String::from_qstring (sentence).str ();
}

ScriptRunResult
ScriptService::run_file (
  const operations::OperationDispatcher &dispatcher,
  const std::filesystem::path           &file)
{
  QByteArray bytes;
  try
    {
      bytes = utils::io::read_file_contents (file);
    }
  catch (const utils::ZrythmException &e)
    {
      const auto reason = e.what_string ();
      return { ScriptOutcome::NotRead, std::string (reason.view ()), 0 };
    }
  const std::string_view source{
    bytes.constData (), static_cast<std::size_t> (bytes.size ())
  };
  if (!operations::is_valid_utf8 (source))
    {
      return {
        ScriptOutcome::NotRead,
        utils::Utf8String::from_qstring (
          QObject::tr ("the file is not UTF-8 text"))
          .str (),
        0
      };
    }
  const auto file_name = utils::Utf8String::from_path (file);
  return run (dispatcher, source, file_name.view ());
}

ScriptRunResult
ScriptService::run (
  const operations::OperationDispatcher &dispatcher,
  std::string_view                       source,
  std::string_view                       file_name)
{
  QJSEngine engine;
  install_registry_bridge (engine, dispatcher.registry (), dispatcher);

  const auto evaluation = impl_->watchdog.evaluate (
    engine, utils::Utf8String::from_utf8_encoded_string (source).to_qstring (),
    utils::Utf8String::from_utf8_encoded_string (file_name).to_qstring ());

  if (evaluation.interrupted)
    {
      return {
        ScriptOutcome::Interrupted,
        utils::Utf8String::from_qstring (
          QObject::tr ("it did not end within %1 milliseconds")
            .arg (impl_->watchdog.timeout ().count ()))
          .str (),
        0
      };
    }
  // The stack names every exception the script threw. A syntax error
  // that the parser reports without a position comes back as an Error
  // object named SyntaxError and with an empty stack.
  const auto &result = evaluation.result;
  const bool  unlocated_syntax_error =
    result.isError ()
    && result.property (QStringLiteral ("name")).toString ()
         == QStringLiteral ("SyntaxError");
  if (!evaluation.stack.isEmpty () || unlocated_syntax_error)
    {
      const auto message = utils::Utf8String::from_qstring (result.toString ());
      return {
        ScriptOutcome::Failed, std::string (message.view ()),
        result.isError ()
          ? result.property (QStringLiteral ("lineNumber")).toInt ()
          : 0
      };
    }
  return {};
}

} // namespace zrythm::frontends::scripting
