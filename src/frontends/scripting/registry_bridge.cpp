// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cmath>
#include <cstdint>
#include <expected>
#include <memory>
#include <string_view>
#include <utility>

#include "frontends/scripting/registry_bridge.h"
#include "utils/utf8_string.h"

#include "operations/operation.h"
#include "operations/operation_report_json.h"

namespace zrythm::frontends::scripting
{

namespace
{

/**
 * Every whole number up to this bound is exact in a script number;
 * larger ones may have lost digits.
 */
constexpr double kMaxExactScriptInteger = 9007199254740992.0;

/** Calls the JSON function named @p name of @p engine with @p argument. */
QJSValue
call_json_function (QJSEngine &engine, const char * name, const QJSValue &argument)
{
  const auto function = engine.evaluate (QString::fromLatin1 (name));
  return function.call ({ argument });
}

/** The text that @p value holds, in UTF-8. */
std::string
text_of (const QJSValue &value)
{
  return utils::Utf8String::from_qstring (value.toString ()).str ();
}

/** Throws @p message as a type error of @p engine and returns nothing. */
QJSValue
refuse_arguments (QJSEngine &engine, const QString &message)
{
  engine.throwError (QJSValue::TypeError, message);
  return {};
}

/**
 * Renders @p json as a script value of @p engine. An object becomes a
 * plain script object, an array a script array, and so on.
 */
QJSValue
json_to_script_value (QJSEngine &engine, const nlohmann::json &json)
{
  // the engine builds the plain values itself from the JSON text
  const std::string text = json.dump ();
  return call_json_function (
    engine, "JSON.parse",
    QJSValue (utils::Utf8String::from_utf8_encoded_string (text).to_qstring ()));
}

} // namespace

namespace scripting_detail
{

std::expected<nlohmann::json, std::string>
script_value_to_json (QJSEngine &engine, const QJSValue &value)
{
  const auto text = call_json_function (engine, "JSON.stringify", value);
  if (text.isError ())
    {
      // JSON.stringify threw, for example on an object with a cycle
      return std::unexpected (
        "a value that JSON.stringify rejected: "
        + text_of (text.property (QStringLiteral ("message"))));
    }
  if (text.isUndefined ())
    {
      // JSON.stringify gives no text for a function or a symbol
      return std::unexpected (
        "a function or a symbol, which JSON has no form for");
    }
  const auto json = nlohmann::json::parse (text_of (text), nullptr, false);
  if (json.is_discarded ())
    {
      return std::unexpected ("a value that is not plain data");
    }
  return json;
}

DispatchBridge::DispatchBridge (
  QJSEngine                             &engine,
  const operations::OperationDispatcher &dispatcher,
  std::optional<operations::CallerId>    caller,
  scripting_detail::BeforeCall           before_call)
    : engine_ (engine), dispatcher_ (dispatcher), caller_ (std::move (caller)),
      before_call_ (std::move (before_call))
{
}

QJSValue
DispatchBridge::call (
  const QString  &id,
  const QJSValue &args,
  const QJSValue &expected_revision)
{
  if (before_call_)
    {
      auto failure = before_call_ ();
      if (failure.has_value ())
        {
          operations::OperationReport report;
          report.status = operations::OperationStatus::Error;
          report.message = std::move (*failure);
          const auto revision =
            dispatcher_.environment ().undo_stack ().revision ();
          report.revision_before = revision;
          report.revision_after = revision;
          return json_to_script_value (
            engine_, operations::report_to_json (report));
        }
    }

  // the two views point into written_id, which outlives the dispatch
  const auto written_id = utils::Utf8String::from_qstring (id);
  const auto view = written_id.view ();
  const auto dot = view.find ('.');
  if (dot == std::string_view::npos)
    {
      return refuse_arguments (
        engine_, QStringLiteral ("the id must be written as 'group.function'"));
    }
  const operations::OperationId operation_id{
    view.substr (0, dot), view.substr (dot + 1)
  };

  nlohmann::json json_args = nlohmann::json::object ();
  if (!args.isUndefined () && !args.isNull ())
    {
      if (!args.isObject () || args.isArray ())
        {
          return refuse_arguments (
            engine_, QStringLiteral ("the arguments must be an object"));
        }
      auto json = script_value_to_json (engine_, args);
      if (!json.has_value ())
        {
          return refuse_arguments (
            engine_,
            utils::Utf8String::from_utf8_encoded_string (
              "the value cannot be sent to an operation: it is " + json.error ())
              .to_qstring ());
        }
      json_args = std::move (*json);
    }

  operations::DispatchOptions options;
  options.caller = caller_;
  if (!expected_revision.isUndefined () && !expected_revision.isNull ())
    {
      const double number =
        expected_revision.isNumber () ? expected_revision.toNumber () : -1.0;
      if (
        number < 0 || number != std::floor (number)
        || number > kMaxExactScriptInteger)
        {
          return refuse_arguments (
            engine_,
            QStringLiteral ("expected_revision must be a non-negative integer"));
        }
      options.expected_revision = static_cast<std::uint64_t> (number);
    }

  // the registry reports an id that names no operation
  const auto report = dispatcher_.dispatch (operation_id, json_args, options);
  return json_to_script_value (engine_, operations::report_to_json (report));
}

} // namespace scripting_detail

void
install_registry_bridge (
  QJSEngine                             &engine,
  const operations::OperationRegistry   &registry,
  const operations::OperationDispatcher &dispatcher,
  std::optional<operations::CallerId>    caller,
  scripting_detail::BeforeCall           before_call)
{
  auto bridge = std::make_unique<scripting_detail::DispatchBridge> (
    engine, dispatcher, std::move (caller), std::move (before_call));
  // the engine owns the bridge, so it outlives every function that reaches it
  bridge->setParent (&engine);
  const QJSValue bridge_value = engine.newQObject (bridge.get ());
  QJSEngine::setObjectOwnership (bridge.get (), QJSEngine::CppOwnership);
  (void) bridge.release ();

  nlohmann::json operations = nlohmann::json::array ();
  for (const auto &operation : registry.operations ())
    {
      operations.push_back (
        nlohmann::json{
          { "group",          std::string (operation.id ().group)    },
          { "function",       std::string (operation.id ().function) },
          { "id",             operation.id ().to_string ()           },
          { "has_parameters", !operation.parameter_names ().empty () },
      });
    }

  // builds the zrythm object: one nested function per operation
  const auto     build_api = engine.evaluate (QStringLiteral (R"js(
    (function (bridge, operations) {
      const api = {
        call: function (id, args, expected_revision) {
          return bridge.call (id, args, expected_revision);
        }
      };
      for (const operation of operations) {
        const own = Object.prototype.hasOwnProperty.call (api, operation.group);
        const group = own ? api[operation.group] : (api[operation.group] = {});
        group[operation.function] = operation.has_parameters
          ? function (args, expected_revision) {
              return bridge.call (operation.id, args, expected_revision);
            }
          : function (expected_revision) {
              return bridge.call (operation.id, undefined, expected_revision);
            };
      }
      return api;
    })
  )js"));
  const QJSValue api = build_api.call (
    { bridge_value, json_to_script_value (engine, operations) });
  engine.globalObject ().setProperty (QStringLiteral ("zrythm"), api);
}

} // namespace zrythm::frontends::scripting
