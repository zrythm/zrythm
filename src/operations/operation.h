// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "utils/refusal.h"
#include "utils/utf8_string.h"

#include <QUuid>

#include <nlohmann/json.hpp>

namespace zrythm::operations
{

/**
 * What part of the world an operation touches.
 *
 * - Edit: changes the project document. Always goes through undo commands.
 * - Control: changes runtime application state (engine, transport, files).
 * - Query: returns data without changing anything.
 */
enum class OperationKind
{
  Edit,
  Control,
  Query,
};

/**
 * Whether a dispatch of an operation must carry the expected revision
 * although the operation's kind needs none.
 *
 * Every Edit requires the revision through its kind. A Control operation
 * that moves the undo history declares RevisionRequirement::Required, so
 * that a caller acting on a history it no longer knows is refused.
 */
enum class RevisionRequirement
{
  /** The rule of the operation's kind applies. */
  KindDefault,
  /** The dispatch must carry the expected revision. */
  Required,
};

/**
 * The identity of an operation: the group it belongs to and its function
 * inside that group.
 *
 * The group is one lowercase word. The function is lowercase snake_case:
 * a lowercase letter, then lowercase letters, digits and underscores. A
 * frontend renders the two parts in the syntax of its protocol. Both
 * strings must have static storage duration, like string literals.
 */
struct OperationId
{
  std::string_view group;
  std::string_view function;

  bool operator== (const OperationId &) const = default;

  /** The id in its written form, "group.function". */
  [[nodiscard]] std::string to_string () const
  {
    return std::string (group) + "." + std::string (function);
  }
};

/**
 * The identity of one caller of operations.
 *
 * A dispatch names its caller with DispatchOptions::caller. The caller
 * that begins a transaction owns it: while the transaction is open its
 * Edits pass, and the Edits of every other caller are refused with a
 * message that names the owner. Two callers are told apart by id; the
 * name only appears in messages. operator== compares the id and the
 * name.
 */
struct CallerId
{
  /** A string that tells this caller apart from every other caller. */
  std::string id;
  /** The caller's name in messages, for example "the script 'a.js'". */
  std::string name;

  bool operator== (const CallerId &) const = default;
};

/** A caller with a new id that no caller had before, named @p name. */
[[nodiscard]] inline CallerId
make_caller (std::string name)
{
  return CallerId{
    .id =
      utils::Utf8String::from_qstring (
        QUuid::createUuid ().toString (QUuid::WithoutBraces))
        .str (),
    .name = std::move (name)
  };
}

namespace detail
{
constexpr auto is_lowercase_letter = [] (char c) {
  return c >= 'a' && c <= 'z';
};
constexpr auto is_digit = [] (char c) { return c >= '0' && c <= '9'; };
} // namespace detail

/**
 * Whether @p name is lowercase snake_case: a lowercase letter, then
 * lowercase letters, digits and underscores.
 */
[[nodiscard]] inline bool
is_lowercase_snake_case (std::string_view name)
{
  return !name.empty () && detail::is_lowercase_letter (name.front ())
         && std::ranges::all_of (name, [] (char c) {
              return detail::is_lowercase_letter (c) || detail::is_digit (c)
                     || c == '_';
            });
}

/** The naming rule @p id breaks, or no value when the id is valid. */
[[nodiscard]] inline std::optional<std::string_view>
check_operation_id (OperationId id)
{
  if (id.group.empty () || !detail::is_lowercase_letter (id.group.front ()))
    {
      return "the group must start with a lowercase letter";
    }
  if (!std::ranges::all_of (id.group, [] (char c) {
        return detail::is_lowercase_letter (c) || detail::is_digit (c);
      }))
    {
      return "the group must be one lowercase word";
    }
  if (!is_lowercase_snake_case (id.function))
    {
      return "the function must be lowercase snake_case";
    }
  return std::nullopt;
}

/** Why an operation rejected its input or state. */
struct Refusal
{
  utils::RefusalKind kind;
  std::string        reason;
};

enum class OperationStatus
{
  /** The operation completed. */
  Applied,

  /** The operation rejected the request; nothing changed. */
  Refused,

  /**
   * The operation could not run, or ran only partially (unknown name, a
   * refused command push, internal failure). command_texts lists what
   * ran; the caller must not assume a retry is safe.
   */
  Error,
};

/**
 * A reference to an object of a session as plain data: its registry
 * UUID and a kind name. It holds no pointer.
 */
struct ObjectRef
{
  std::string uuid;
  std::string kind;

  bool operator== (const ObjectRef &) const = default;
};

/** Whether a job still runs, or how it ended. */
enum class JobState
{
  /** The work runs. */
  Running,
  /** The work ended without an error. */
  Succeeded,
  /** The work ended with an error. */
  Failed,
  /** The work was canceled before it ended. */
  Canceled,
};

/** The name of @p state in a report. */
[[nodiscard]] constexpr std::string_view
to_string (JobState state)
{
  switch (state)
    {
    case JobState::Running:
      return "running";
    case JobState::Succeeded:
      return "succeeded";
    case JobState::Failed:
      return "failed";
    case JobState::Canceled:
      return "canceled";
    }
  std::unreachable ();
}

/**
 * The asynchronous work an operation started, as plain data.
 *
 * The operation returned its report when the work started. The work
 * ends later.
 */
struct Job
{
  /** The UUID of the job, without braces. */
  std::string id;
  /** The id of the operation that started the job, "group.function". */
  std::string kind;
  JobState    state{ JobState::Running };
  /** The error of a failed job; empty in the other states. */
  std::string error;

  /** Whether the job ended, with or without an error. */
  bool ended () const { return state != JobState::Running; }
};

/**
 * The outcome of one operation invocation.
 *
 * A refusal is a normal outcome: the operation validated its input or the
 * project state and rejected the request with a reason, and the project is
 * unchanged.
 */
struct OperationReport
{
  OperationStatus status = OperationStatus::Error;

  /** Refusal reason or error message; empty when applied. */
  std::string message;

  /** Why the operation refused; meaningful when status is Refused. */
  utils::RefusalKind refusal_kind = utils::RefusalKind::InvalidParameter;

  /** Result payload of a query, or extra data for the caller. */
  nlohmann::json result = nullptr;

  /** Texts of the commands the stack accepted, in order. */
  std::vector<std::string> command_texts;

  /** Objects changed by this invocation. */
  std::vector<ObjectRef> affected_objects;

  /**
   * The project revision before and after this invocation, from the undo
   * stack's journal sequence.
   *
   * The two are equal whenever the invocation moved the history neither
   * way: it pushed no command and undid or redid no entry. An operation
   * that only applies runtime state leaves them equal, so its applied
   * report can describe changes the revisions do not track. On a refusal
   * both carry the current revision, so a refused client can re-read and
   * retry.
   */
  std::uint64_t revision_before = 0;
  std::uint64_t revision_after = 0;

  /**
   * The job the report refers to, when it refers to one: the
   * asynchronous work the invocation started, or the job a query was
   * asked about. The job carries its state at the time the report was
   * made.
   */
  std::optional<Job> job;

  bool applied () const { return status == OperationStatus::Applied; }
  bool refused () const { return status == OperationStatus::Refused; }
  bool failed () const { return status == OperationStatus::Error; }

  /**
   * The UUID that the result carries under @p key, or no value when
   * the report did not apply or the result carries no UUID string
   * under @p key. An operation that adds an object names the object
   * there.
   */
  [[nodiscard]] std::optional<QUuid> added_uuid (std::string_view key) const;
};

/**
 * Name and documentation of one operation parameter.
 *
 * The name is lowercase snake_case. Both strings must have static
 * storage duration, like string literals.
 */
struct ParamSpec
{
  std::string_view name;
  std::string_view description;
};

/**
 * The name of the expected revision argument, in a tool definition and in
 * a tool call.
 */
inline constexpr std::string_view kExpectedRevisionArgument =
  "expected_revision";

/**
 * The naming rule @p names break, or no value when every name is allowed.
 *
 * Each name is lowercase snake_case, no name repeats, and no parameter
 * carries the name of the expected revision argument.
 */
[[nodiscard]] inline std::optional<std::string_view>
check_parameter_names (std::span<const std::string_view> names)
{
  if (std::ranges::contains (names, kExpectedRevisionArgument))
    {
      return "the parameter name 'expected_revision' is reserved";
    }
  for (const auto &name : names)
    {
      if (!is_lowercase_snake_case (name))
        {
          return "a parameter name must be lowercase snake_case";
        }
      if (std::ranges::count (names, name) > 1)
        {
          return "a parameter name repeats";
        }
    }
  return std::nullopt;
}

} // namespace zrythm::operations
