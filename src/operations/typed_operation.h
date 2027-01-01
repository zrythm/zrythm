// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <concepts>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

#include "utils/refusal.h"

#include "operations/operation.h"
#include "operations/operation_context.h"
#include "operations/param_types.h"
#include "operations/transaction_tracker.h"
#include <fmt/format.h>
#include <nlohmann/json.hpp>

namespace zrythm::operations::detail
{

/**
 * Extracts the parameter types of a lambda or other callable with one
 * (non-generic) operator().
 *
 * This is the single seam between a typed handler signature and its
 * parameter metadata; nothing outside this namespace needs to know how
 * signatures are inspected.
 */
template <typename T> struct member_function_traits;

template <typename C, typename R, typename... A>
struct member_function_traits<R (C::*) (A...) const>
{
  using args = std::tuple<A...>;
};

template <typename T>
using callable_args_t = typename member_function_traits<
  decltype (&std::remove_cvref_t<T>::operator())>::args;

} // namespace zrythm::operations::detail

namespace zrythm::operations::detail
{

/** The type an optional parameter holds; void for every other type. */
template <typename T> struct optional_value_type
{
  using type = void;
};

template <typename T> struct optional_value_type<std::optional<T>>
{
  using type = T;
};

/** Whether @p T is the value type of an optional parameter. */
template <typename T>
inline constexpr bool is_optional_v =
  !std::same_as<typename optional_value_type<T>::type, void>;

/**
 * Whether @p Value is a pointer to @p Object or to a class derived
 * from it.
 */
template <typename Value, typename Object>
concept PointerTo =
  std::is_pointer_v<Value>
  && std::is_base_of_v<Object, std::remove_pointer_t<Value>>;

/**
 * Whether @p Value is a pointer to one of the alternatives of the
 * variant @p Variant or to a class derived from it.
 */
template <typename Value, typename Variant>
inline constexpr bool is_variant_alternative_v = false;

template <typename Value, typename... Alternatives>
inline constexpr bool
  is_variant_alternative_v<Value, std::variant<Alternatives...>> =
    ((std::is_pointer_v<Alternatives>
      && PointerTo<Value, std::remove_pointer_t<Alternatives>>)
     || ...);

} // namespace zrythm::operations::detail

namespace zrythm::operations
{

/**
 * Whether @p Value can be passed for a parameter whose value type is
 * @p ValueType: the value type itself, a pointer to a class derived
 * from the pointee of a pointer value type, for an optional parameter
 * an absent value or the contained type, and for a variant of pointer
 * types a pointer to one of them or to a class derived from it.
 */
template <typename Value, typename ValueType>
concept ParamValue =
  std::same_as<Value, ValueType>
  || (std::is_pointer_v<ValueType> && detail::PointerTo<Value, std::remove_pointer_t<ValueType>>)
  || (std::same_as<Value, std::nullopt_t> && detail::is_optional_v<ValueType>)
  || std::same_as<Value, typename detail::optional_value_type<ValueType>::type>
  || detail::is_variant_alternative_v<Value, ValueType>;

/**
 * An operation declaration: a typed handler plus its metadata.
 *
 * The handler's signature is the parameter schema. It takes an
 * OperationContext followed by one value per parameter spec, in the same
 * order, and each parameter type must satisfy ParamType. A mismatch
 * between the specs and the signature is a compile error.
 *
 * Handlers return an OperationReport built from the context (applied or
 * refused); the dispatcher fills in pushed commands, affected objects and
 * the job of the asynchronous work the handler started.
 *
 * @p result_description states what an applied report holds in its
 * result member.
 *
 * @p revision_requirement states whether a dispatch must carry the
 * expected revision when the kind alone does not demand it.
 */
template <typename Handler, std::size_t NumParams> class TypedOperation
{
public:
  using Args = detail::callable_args_t<Handler>;

  static_assert (
    std::tuple_size_v<Args> == NumParams + 1,
    "the handler must take OperationContext& followed by one value per "
    "parameter spec");
  static_assert (
    std::is_same_v<std::tuple_element_t<0, Args>, OperationContext &>,
    "the handler's first parameter must be OperationContext&");

  template <std::size_t Index>
  using param_at = std::tuple_element_t<Index + 1, Args>;

  static_assert (
    []<std::size_t... I> (std::index_sequence<I...>) {
      return (ParamType<param_at<I>> && ...);
    }(std::make_index_sequence<NumParams>{}),
    "every handler parameter after the context must be a parameter type "
    "(ParamType)");

  TypedOperation (
    OperationKind                    kind,
    OperationId                      id,
    std::string_view                 summary,
    std::array<ParamSpec, NumParams> specs,
    std::string_view                 result_description,
    Handler                          handler,
    RevisionRequirement revision_requirement = RevisionRequirement::KindDefault)
      : kind_ (kind), id_ (id), summary_ (std::string (summary)),
        result_description_ (std::string (result_description)), specs_ (specs),
        handler_ (std::move (handler)),
        revision_requirement_ (revision_requirement)
  {
  }

  OperationKind      kind () const { return kind_; }
  const OperationId &id () const { return id_; }
  const std::string &summary () const { return summary_; }

  /** What an applied report of the operation holds in its result. */
  const std::string &result_description () const { return result_description_; }

  /** The parameter specs, in declaration order. */
  std::span<const ParamSpec> parameter_specs () const { return specs_; }

  /**
   * Whether a dispatch must carry the expected revision.
   *
   * True for every Edit, and for an operation declared with
   * RevisionRequirement::Required.
   */
  [[nodiscard]] bool requires_expected_revision () const
  {
    return kind_ == OperationKind::Edit
           || revision_requirement_ == RevisionRequirement::Required;
  }

  /**
   * Validates the arguments and runs the handler for @p caller.
   *
   * An Edit of a caller that does not own the open group of the undo
   * history is refused with InvalidState first (see
   * TransactionTracker::check_call()). Parameter validation failures,
   * non-object arguments and undeclared argument names are refused
   * before the handler runs.
   */
  OperationReport invoke (
    const nlohmann::json          &args,
    OperationEnvironment          &env,
    const std::optional<CallerId> &caller = std::nullopt) const
  {
    const auto       revision_before = env.undo_stack ().revision ();
    OperationContext ctx (env, id_, caller);
    if (auto refused = refuse_unowned_edit (ctx, caller); refused.has_value ())
      {
        return finish_invocation (
          ctx, env, revision_before, std::move (*refused));
      }
    OperationReport report =
      invoke_with (args, ctx, std::make_index_sequence<NumParams>{});
    return finish_invocation (ctx, env, revision_before, std::move (report));
  }

  /**
   * Validates the given values and runs the handler for @p caller,
   * without JSON.
   *
   * Each argument must be a value its parameter type accepts (see
   * ParamValue), in declaration order; anything else is a compile
   * error. An Edit of a caller that does not own the open group of the
   * undo history is refused with InvalidState (see
   * TransactionTracker::check_call()), also for a dispatch that names
   * no caller. A value a parameter type rejects is refused before the
   * handler runs.
   */
  template <typename... Values>
  OperationReport invoke_typed (
    OperationEnvironment          &env,
    const std::optional<CallerId> &caller,
    Values &&... values) const
  {
    static_assert (
      sizeof...(Values) == NumParams,
      "the handler takes exactly one value per parameter spec");
    const auto       revision_before = env.undo_stack ().revision ();
    OperationContext ctx (env, id_, caller);
    if (auto refused = refuse_unowned_edit (ctx, caller); refused.has_value ())
      {
        return finish_invocation (
          ctx, env, revision_before, std::move (*refused));
      }
    OperationReport report = invoke_typed_with (
      ctx, std::index_sequence_for<Values...>{},
      std::forward<Values> (values)...);
    return finish_invocation (ctx, env, revision_before, std::move (report));
  }

  /**
   * The MCP-style tool definition derived from this declaration,
   * published under @p tool_name.
   *
   * A query carries the annotations that it changes nothing, so no call of it
   * destroys anything and a repeated call has no further effect. An operation
   * that requires the expected revision also takes it as a required argument:
   * the project revision the caller last saw. The other kinds carry no
   * annotations, so each hint keeps its default.
   */
  nlohmann::json make_tool_definition (std::string_view tool_name) const
  {
    nlohmann::json properties = nlohmann::json::object ();
    nlohmann::json required = nlohmann::json::array ();
    add_param_schemas (
      std::make_index_sequence<NumParams>{}, properties, required);
    if (requires_expected_revision ())
      {
        properties[kExpectedRevisionArgument] = {
          { "type",        "integer"                             },
          { "minimum",     0                                     },
          { "description",
           "The project revision the caller last saw. The operation is "
            "refused when the current revision differs from it." },
        };
        required.push_back (kExpectedRevisionArgument);
      }
    nlohmann::json definition{
      { "name",        std::string (tool_name) },
      { "description", summary_with_result ()  },
      { "inputSchema",
       {
          { "type", "object" },
          { "properties", std::move (properties) },
          { "required", std::move (required) },
          { "additionalProperties", false },
        }                                      },
    };
    if (kind_ == OperationKind::Query)
      {
        definition["annotations"] = {
          { "readOnlyHint",    true  },
          { "destructiveHint", false },
          { "idempotentHint",  true  },
        };
      }
    return definition;
  }

private:
  /**
   * The summary as a sentence, followed by the result description, for
   * the description of a tool.
   */
  [[nodiscard]] std::string summary_with_result () const
  {
    std::string text = summary_;
    if (!text.ends_with ('.'))
      {
        text += '.';
      }
    return text + ' ' + result_description_;
  }

  /**
   * The refused report of an Edit that @p caller may not make while a
   * group of the undo history is open, or no value when the call may
   * go on.
   */
  std::optional<OperationReport> refuse_unowned_edit (
    OperationContext              &ctx,
    const std::optional<CallerId> &caller) const
  {
    auto refusal = ctx.environment ().transactions ().check_call (kind_, caller);
    if (!refusal.has_value ())
      {
        return std::nullopt;
      }
    return ctx.refused (std::move (*refusal));
  }

  template <std::size_t... I>
  void add_param_schemas (
    std::index_sequence<I...>,
    nlohmann::json &properties,
    nlohmann::json &required) const
  {
    (
      [&] {
        nlohmann::json schema = param_at<I>::describe ();
        schema["description"] = std::string (specs_[I].description);
        properties[std::string (specs_[I].name)] = std::move (schema);
        if (param_at<I>::is_required ())
          {
            required.push_back (std::string (specs_[I].name));
          }
      }(),
      ...);
  }

  template <typename Param>
  static std::expected<Param, Refusal> parse_one (
    const nlohmann::json       &args,
    const ParamSpec            &spec,
    const OperationEnvironment &env,
    std::optional<Refusal>     &failure)
  {
    if (failure.has_value ())
      {
        return std::unexpected (*failure);
      }
    const nlohmann::json value =
      args.contains (spec.name) ? args.at (spec.name) : nlohmann::json{};
    auto parsed = Param::parse (value, env);
    if (!parsed.has_value ())
      {
        failure = Refusal{
          parsed.error ().kind,
          fmt::format ("parameter '{}': {}", spec.name, parsed.error ().reason)
        };
        return std::unexpected (*failure);
      }
    return parsed;
  }

  template <typename Param>
  static std::expected<Param, Refusal> from_value_one (
    typename Param::ValueType value,
    const ParamSpec          &spec,
    std::optional<Refusal>   &failure)
  {
    if (failure.has_value ())
      {
        return std::unexpected (*failure);
      }
    auto parsed = Param::from_value (std::move (value));
    if (!parsed.has_value ())
      {
        failure = Refusal{
          parsed.error ().kind,
          fmt::format ("parameter '{}': {}", spec.name, parsed.error ().reason)
        };
        return std::unexpected (*failure);
      }
    return parsed;
  }

  /**
   * Refuses @p args when it is not a JSON object, or when it carries a key
   * the operation does not declare.
   */
  std::optional<Refusal>
  validate_argument_names (const nlohmann::json &args) const
  {
    if (!args.is_object ())
      {
        return Refusal{
          .kind = utils::RefusalKind::InvalidParameter,
          .reason = "arguments must be a JSON object",
        };
      }
    for (const auto &[key, _] : args.items ())
      {
        const std::string_view key_view{ key };
        if (!std::ranges::contains (specs_, key_view, &ParamSpec::name))
          {
            return Refusal{
              .kind = utils::RefusalKind::InvalidParameter,
              .reason = fmt::format ("unknown parameter '{}'", key),
            };
          }
      }
    return std::nullopt;
  }

  template <std::size_t... I>
  OperationReport invoke_with (
    const nlohmann::json &args,
    OperationContext     &ctx,
    std::index_sequence<I...>) const
  {
    if (auto refusal = validate_argument_names (args); refusal.has_value ())
      {
        return ctx.refused (refusal->kind, std::move (refusal->reason));
      }
    std::optional<Refusal> failure;
    [[maybe_unused]] auto  parsed = std::tuple{
      parse_one<param_at<I>> (args, specs_[I], ctx.environment (), failure)...
    };
    if (failure.has_value ())
      {
        return ctx.refused (failure->kind, std::move (failure->reason));
      }
    return std::apply (
      handler_,
      std::tuple_cat (
        std::forward_as_tuple (ctx),
        std::tuple{ std::move (*std::get<I> (parsed))... }));
  }

  template <std::size_t... I, typename... Values>
  OperationReport invoke_typed_with (
    OperationContext &ctx,
    std::index_sequence<I...>,
    Values... values) const
  {
    static_assert (
      (ParamValue<Values, typename param_at<I>::ValueType> && ...),
      "each argument must be its parameter's value type, in declaration "
      "order");
    std::optional<Refusal> failure;
    [[maybe_unused]] auto  parsed = std::tuple{ from_value_one<param_at<I>> (
      typename param_at<I>::ValueType{ std::move (values) }, specs_[I],
      failure)... };
    if (failure.has_value ())
      {
        return ctx.refused (failure->kind, std::move (failure->reason));
      }
    return std::apply (
      handler_,
      std::tuple_cat (
        std::forward_as_tuple (ctx),
        std::tuple{ std::move (*std::get<I> (parsed))... }));
  }

  /**
   * Fills the report with what the invocation did to the history and
   * the asynchronous work it started.
   */
  OperationReport finish_invocation (
    OperationContext     &ctx,
    OperationEnvironment &env,
    std::uint64_t         revision_before,
    OperationReport       report) const
  {
    auto final =
      detail::finalize_report (ctx, env, revision_before, std::move (report));
    ctx.attach_started_job (env.jobs (), final);
    return final;
  }

  OperationKind                    kind_;
  OperationId                      id_;
  std::string                      summary_;
  std::string                      result_description_;
  std::array<ParamSpec, NumParams> specs_;
  Handler                          handler_;
  RevisionRequirement              revision_requirement_;
};

/**
 * Deduction guides so lambda handlers deduce their type and spec count.
 */
template <typename Handler, std::size_t NumParams>
TypedOperation (
  OperationKind,
  OperationId,
  std::string_view,
  std::array<ParamSpec, NumParams>,
  std::string_view,
  Handler) -> TypedOperation<Handler, NumParams>;

template <typename Handler, std::size_t NumParams>
TypedOperation (
  OperationKind,
  OperationId,
  std::string_view,
  std::array<ParamSpec, NumParams>,
  std::string_view,
  Handler,
  RevisionRequirement) -> TypedOperation<Handler, NumParams>;

} // namespace zrythm::operations
