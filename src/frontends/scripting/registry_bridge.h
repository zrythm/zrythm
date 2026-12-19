// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <expected>
#include <string>

#include <QJSEngine>
#include <QJSValue>
#include <QObject>
#include <QString>

#include "operations/operation_dispatcher.h"
#include "operations/operation_registry.h"
#include <nlohmann/json.hpp>

namespace zrythm::frontends::scripting
{

namespace scripting_detail
{

/**
 * Returns the plain data that @p value holds, as JSON, or a
 * description of @p value when it is not plain data, for example a
 * function or an object with a cycle.
 */
[[nodiscard]] std::expected<nlohmann::json, std::string>
script_value_to_json (QJSEngine &engine, const QJSValue &value);

/**
 * The native call under every function of a script's zrythm object.
 *
 * Scripts do not reach this object: only the functions that
 * install_registry_bridge() installs hold its wrapper.
 */
class DispatchBridge final : public QObject
{
  Q_OBJECT

public:
  DispatchBridge (
    QJSEngine                             &engine,
    const operations::OperationDispatcher &dispatcher);

  /**
   * Runs the operation whose written id is @p id ("group.function") and
   * returns its report as plain data. An id that names no operation
   * gives the error report of the registry.
   *
   * @p args holds the operation's parameters, or nothing. @p
   * expected_revision is the project revision the script last saw. A
   * misuse of any of the three throws a script exception.
   */
  Q_INVOKABLE QJSValue call (
    const QString  &id,
    const QJSValue &args,
    const QJSValue &expected_revision);

private:
  QJSEngine                             &engine_;
  const operations::OperationDispatcher &dispatcher_;
};

} // namespace scripting_detail

/**
 * Installs the operations of @p registry in @p engine as the one global
 * object "zrythm", for dispatch through @p dispatcher.
 *
 * Each operation "group.function" becomes zrythm.group.function. An
 * operation with parameters is called as fn(args, expectedRevision),
 * where args holds the parameters; one without parameters is called as
 * fn(expectedRevision). Operations that require the project revision
 * refuse a call without it. zrythm.call(id, args, expectedRevision)
 * takes an id that the script builds at run time.
 *
 * Every call returns the operation report as plain data. Only a misuse
 * of the bridge throws: an id not written as "group.function",
 * arguments that are not an object or hold something other than plain
 * data, or an expected revision that is not a non-negative integer.
 */
void
install_registry_bridge (
  QJSEngine                             &engine,
  const operations::OperationRegistry   &registry,
  const operations::OperationDispatcher &dispatcher);

} // namespace zrythm::frontends::scripting
