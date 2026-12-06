// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <algorithm>
#include <concepts>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "utils/format_qt.h"

#include "dsp/parameter.h"
#include "dsp/port.h"
#include "dsp/tick_types.h"
#include "structure/tracks/channel_send.h"
#include "structure/tracks/track.h"
#include "utils/color.h"
#include "utils/enum_utils.h"
#include "utils/iobject_registry.h"
#include "utils/refusal.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <QStringDecoder>
#include <QUuid>

#include "operations/operation.h"
#include "operations/operation_environment.h"
#include <fmt/format.h>
#include <nlohmann/json.hpp>
#include <type_safe/strong_typedef.hpp>

namespace zrythm::structure::tracks
{
class Track;
}

namespace zrythm::operations
{

/**
 * A parameter type usable in an operation handler signature.
 *
 * A parameter type describes itself as a JSON Schema fragment (describe),
 * states whether callers must supply it (is_required), turns a JSON value
 * into its own value form (parse), and validates a value given directly
 * by C++ callers (from_value). Both entry points refuse input they
 * cannot accept; the JSON value is null when the caller did not supply
 * the parameter.
 */
template <typename P>
concept ParamType =
  requires (const nlohmann::json &value, const OperationEnvironment &env) {
    { P::is_required () } -> std::convertible_to<bool>;
    { P::describe () } -> std::same_as<nlohmann::json>;
    { P::parse (value, env) } -> std::same_as<std::expected<P, Refusal>>;
    {
      P::from_value (std::declval<typename P::ValueType> ())
    } -> std::same_as<std::expected<P, Refusal>>;
  };

/**
 * Returns whether the given bytes are well-formed UTF-8.
 *
 * Utf8String accepts unchecked input, so strings from callers must be
 * validated before entering one.
 */
inline bool
is_valid_utf8 (std::string_view bytes)
{
  QStringDecoder decoder (
    QStringConverter::Utf8, QStringConverter::Flag::Stateless);
  const QString decoded = decoder.decode (
    QByteArray (bytes.data (), static_cast<qsizetype> (bytes.size ())));
  Q_UNUSED (decoded);
  return !decoder.hasError ();
}

/**
 * Returns a UUID in the string form used in reports.
 */
inline std::string
uuid_to_string (const QUuid &uuid)
{
  return fmt::format ("{}", uuid);
}

/**
 * Parses @p text as a UUID, in any of its string forms.
 *
 * Refuses with InvalidParameter a text that is not a UUID.
 */
[[nodiscard]] inline std::expected<QUuid, Refusal>
parse_uuid (std::string_view text)
{
  const auto uuid =
    QUuid (utils::Utf8String::from_utf8_encoded_string (text).to_qstring ());
  if (uuid.isNull ())
    {
      return std::unexpected (
        Refusal{
          utils::RefusalKind::InvalidParameter,
          fmt::format ("'{}' is not a UUID", text) });
    }
  return uuid;
}

/**
 * Resolves a UUID string against the object registry and returns the
 * registered object cast to T.
 *
 * Refuses values that are not UUIDs or that name no registered object
 * of that type.
 */
template <typename T>
std::expected<T *, Refusal>
resolve_registry_object (
  const utils::IObjectRegistry &registry,
  std::string_view              uuid_string,
  std::string_view              type_label)
{
  const auto uuid = parse_uuid (uuid_string);
  if (!uuid.has_value ())
    {
      return std::unexpected (uuid.error ());
    }
  auto * object = qobject_cast<T *> (registry.find_by_raw_uuid (*uuid));
  if (object == nullptr)
    {
      return std::unexpected (
        Refusal{
          utils::RefusalKind::NotFound,
          fmt::format ("no {} with UUID {}", type_label, uuid_string) });
    }
  return object;
}

/**
 * A required UTF-8 string parameter with length bounds (measured in bytes).
 */
template <std::size_t MinLength, std::size_t MaxLength> class StringParam
{
public:
  using ValueType = utils::Utf8String;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    return {
      { "type",      "string"  },
      { "minLength", MinLength },
      { "maxLength", MaxLength },
    };
  }

  static std::expected<StringParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    if (!value.is_string ())
      {
        return std::unexpected (
          Refusal{ utils::RefusalKind::InvalidParameter, "expected a string" });
      }
    const auto str = value.get<std::string> ();
    if (!is_valid_utf8 (str))
      {
        return std::unexpected (
          Refusal{ utils::RefusalKind::InvalidParameter, "not valid UTF-8" });
      }
    return from_value (utils::Utf8String::from_utf8_encoded_string (str));
  }

  /** Validates a value directly, with the same bounds as parse(). */
  static std::expected<StringParam, Refusal>
  from_value (utils::Utf8String value)
  {
    const auto length = value.view ().size ();
    if (length < MinLength || length > MaxLength)
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::OutOfRange,
            fmt::format (
              "length must be between {} and {} bytes", MinLength, MaxLength) });
      }
    return StringParam{ std::move (value) };
  }

  const utils::Utf8String &value () const { return value_; }

private:
  explicit StringParam (utils::Utf8String value)
      : value_ (std::move (value)) { }
  utils::Utf8String value_;
};

/**
 * A required parameter holding a UUID, given in any of its string
 * forms.
 */
class UuidParam
{
public:
  using ValueType = QUuid;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    return {
      { "type",   "string" },
      { "format", "uuid"   },
    };
  }

  static std::expected<UuidParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    if (!value.is_string ())
      {
        return std::unexpected (
          Refusal{ utils::RefusalKind::InvalidParameter, "expected a UUID" });
      }
    const auto text = value.get<std::string> ();
    const auto uuid = parse_uuid (text);
    if (!uuid.has_value ())
      {
        return std::unexpected (uuid.error ());
      }
    return from_value (*uuid);
  }

  /** Rejects the null UUID. */
  static std::expected<UuidParam, Refusal> from_value (QUuid value)
  {
    if (value.isNull ())
      {
        return std::unexpected (
          Refusal{ utils::RefusalKind::InvalidParameter, "not a UUID" });
      }
    return UuidParam{ std::move (value) };
  }

  /** The UUID in the string form of reports: lowercase, without braces. */
  const std::string &uuid_string () const { return string_; }

private:
  explicit UuidParam (QUuid value) : string_ (uuid_to_string (value)) { }
  std::string string_;
};

/**
 * A required color parameter given as a hex string ("#rrggbb" or
 * "#rrggbbaa").
 */
class HexColorParam
{
public:
  using ValueType = utils::Color;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    return {
      { "type",    "string"                             },
      { "pattern", "^#[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$" },
    };
  }

  static std::expected<HexColorParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    if (!value.is_string ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            "expected a color string like \"#rrggbb\"" });
      }
    const auto str = value.get<std::string> ();
    const auto digit = [] (char c) {
      return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')
             || (c >= 'A' && c <= 'F');
    };
    const bool valid =
      (str.size () == 7 || str.size () == 9) && str[0] == '#'
      && std::ranges::all_of (str.substr (1), digit);
    if (!valid)
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            fmt::format (
              "invalid color '{}': expected \"#rrggbb\" or "
              "\"#rrggbbaa\"",
              str) });
      }
    return HexColorParam{ utils::Color (std::string_view{ str }) };
  }

  /** A constructed color is always valid, so this never refuses. */
  static std::expected<HexColorParam, Refusal> from_value (utils::Color value)
  {
    return HexColorParam{ value };
  }

  const utils::Color &value () const { return value_; }

private:
  explicit HexColorParam (utils::Color value) : value_ (value) { }
  utils::Color value_;
};

/**
 * A required parameter for a scoped enumeration, given as the enumerator
 * name (for example "Audio").
 */
template <typename Enum>
  requires std::is_enum_v<Enum>
class EnumParam
{
public:
  using ValueType = Enum;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    auto names = nlohmann::json::array ();
    for (auto entry : magic_enum::enum_entries<Enum> ())
      {
        names.push_back (std::string (entry.second));
      }
    return {
      { "type", "string"          },
      { "enum", std::move (names) },
    };
  }

  static std::expected<EnumParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &)
  {
    const auto allowed_names = [] {
      std::string joined;
      for (auto name : magic_enum::enum_names<Enum> ())
        {
          if (!joined.empty ())
            {
              joined += ", ";
            }
          joined += std::string (name);
        }
      return joined;
    }();
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    if (!value.is_string ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            fmt::format (
              "expected a name (one of: {}), got {}", allowed_names,
              value.dump ()) });
      }
    const auto str = value.get<std::string> ();
    const auto parsed = magic_enum::enum_cast<Enum> (str);
    if (parsed.has_value ())
      {
        return EnumParam{ *parsed };
      }
    return std::unexpected (
      Refusal{
        utils::RefusalKind::InvalidParameter,
        fmt::format ("'{}' is not one of: {}", str, allowed_names) });
  }

  /** Rejects enumerator values that are not part of the enumeration. */
  static std::expected<EnumParam, Refusal> from_value (Enum value)
  {
    if (magic_enum::enum_contains (value))
      {
        return EnumParam{ value };
      }
    return std::unexpected (
      Refusal{
        utils::RefusalKind::InvalidParameter,
        "not one of this enumeration's values" });
  }

  Enum value () const { return value_; }

private:
  explicit EnumParam (Enum value) : value_ (value) { }
  Enum value_;
};

/**
 * An optional pagination limit for list queries.
 *
 * Defaults to 1000 entries when the caller does not supply it.
 */
class LimitParam
{
public:
  using ValueType = int;

  static constexpr int  default_value = 1000;
  static constexpr int  minimum = 1;
  static constexpr int  maximum = 5000;
  static constexpr bool is_required () { return false; }

  static nlohmann::json describe ()
  {
    return {
      { "type",    "integer"     },
      { "minimum", minimum       },
      { "maximum", maximum       },
      { "default", default_value },
    };
  }

  static std::expected<LimitParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &)
  {
    if (value.is_null ())
      {
        return LimitParam{ default_value };
      }
    if (!value.is_number_integer () && !value.is_number_unsigned ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            fmt::format (
              "expected an integer between {} and {}", minimum, maximum) });
      }
    const auto number = value.get<std::int64_t> ();
    // Check before narrowing: values outside int's range would otherwise
    // wrap into it
    if (number < minimum || number > maximum)
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::OutOfRange,
            fmt::format ("must be between {} and {}", minimum, maximum) });
      }
    return from_value (static_cast<int> (number));
  }

  /** Validates a value directly, with the same range as parse(). */
  static std::expected<LimitParam, Refusal> from_value (int value)
  {
    if (value < minimum || value > maximum)
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::OutOfRange,
            fmt::format ("must be between {} and {}", minimum, maximum) });
      }
    return LimitParam{ value };
  }

  int value () const { return value_; }

private:
  explicit LimitParam (int value) : value_ (value) { }
  int value_;
};

/**
 * A required boolean parameter.
 */
class BoolParam
{
public:
  using ValueType = bool;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    return {
      { "type", "boolean" }
    };
  }

  static std::expected<BoolParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    if (!value.is_boolean ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter, "expected true or false" });
      }
    return from_value (value.get<bool> ());
  }

  /** Any bool is valid, so this never refuses. */
  static std::expected<BoolParam, Refusal> from_value (bool value)
  {
    return BoolParam{ value };
  }

  bool value () const { return value_; }

private:
  explicit BoolParam (bool value) : value_ (value) { }
  bool value_;
};

/**
 * A required floating-point parameter with inclusive bounds.
 */
template <double Min, double Max> class BoundedFloatParam
{
public:
  using ValueType = double;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    return {
      { "type",    "number" },
      { "minimum", Min      },
      { "maximum", Max      },
    };
  }

  static std::expected<BoundedFloatParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    if (!value.is_number ())
      {
        return std::unexpected (
          Refusal{ utils::RefusalKind::InvalidParameter, "expected a number" });
      }
    return from_value (value.get<double> ());
  }

  /** Validates a value directly, with the same bounds as parse(). */
  static std::expected<BoundedFloatParam, Refusal> from_value (double value)
  {
    if (value < Min || value > Max)
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::OutOfRange,
            fmt::format ("must be between {} and {}", Min, Max) });
      }
    return BoundedFloatParam{ value };
  }

  double value () const { return value_; }

private:
  explicit BoundedFloatParam (double value) : value_ (value) { }
  double value_;
};

/**
 * A required number of ticks in one tick space, between Min and Max;
 * a quarter note is 960 ticks.
 *
 * @tparam Tick The tick space of the value: dsp::TimelineTick for a
 * position on the timeline, dsp::ContentTick for a position relative
 * to the start of a clip.
 * @tparam Min The smallest accepted number of ticks.
 * @tparam Max The largest accepted number of ticks.
 */
template <dsp::TickType Tick, double Min, double Max> class TickParam
{
public:
  using ValueType = Tick;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    return {
      { "type",    "number" },
      { "minimum", Min      },
      { "maximum", Max      },
    };
  }

  static std::expected<TickParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    if (!value.is_number ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter, "expected a number of ticks" });
      }
    return from_value (Tick{ units::ticks (value.get<double> ()) });
  }

  /** Validates a value directly, with the same bounds as parse(). */
  static std::expected<TickParam, Refusal> from_value (Tick value)
  {
    // a NaN fails both comparisons
    if (!(value >= Tick{ units::ticks (Min) }
          && value <= Tick{ units::ticks (Max) }))
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::OutOfRange,
            fmt::format ("must be between {} and {} ticks", Min, Max) });
      }
    return TickParam{ value };
  }

  Tick value () const { return value_; }

private:
  explicit TickParam (Tick value) : value_ (value) { }
  Tick value_;
};

/**
 * A required parameter identifying a channel send by its UUID.
 *
 * Parses the UUID and resolves it against the object registry; a UUID
 * that does not name a registered send is refused.
 */
class SendParam
{
public:
  using ValueType = structure::tracks::ChannelSend *;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    return {
      { "type",   "string" },
      { "format", "uuid"   },
    };
  }

  static std::expected<SendParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &env)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    if (!value.is_string ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            "expected the send UUID as a string" });
      }
    const auto str = value.get<std::string> ();
    auto       send = resolve_registry_object<structure::tracks::ChannelSend> (
      env.object_registry (), str, "channel send");
    if (!send.has_value ())
      {
        return std::unexpected (send.error ());
      }
    return SendParam{ send.value (), str };
  }

  /**
   * Takes a live send; the UUID string reported in results is derived
   * from the send itself.
   */
  static std::expected<SendParam, Refusal>
  from_value (structure::tracks::ChannelSend * send)
  {
    if (send == nullptr)
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter,
            "the channel send is required" });
      }
    return SendParam{
      send, uuid_to_string (type_safe::get (send->get_uuid ()))
    };
  }

  structure::tracks::ChannelSend * value () const { return send_; }

  /** The UUID string identifying the send in reports. */
  const std::string &uuid_string () const { return uuid_; }

private:
  explicit SendParam (structure::tracks::ChannelSend * send, std::string uuid)
      : send_ (send), uuid_ (std::move (uuid))
  {
  }
  structure::tracks::ChannelSend * send_;
  std::string                      uuid_;
};

/**
 * A required parameter identifying an audio port by its UUID.
 *
 * Parses the UUID and resolves it against the object registry; a UUID
 * that does not name a registered audio port is refused.
 */
class AudioPortParam
{
public:
  using ValueType = dsp::AudioPort *;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    return {
      { "type",   "string" },
      { "format", "uuid"   },
    };
  }

  static std::expected<AudioPortParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &env)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    if (!value.is_string ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            "expected the port UUID as a string" });
      }
    const auto str = value.get<std::string> ();
    auto       port = resolve_registry_object<dsp::AudioPort> (
      env.object_registry (), str, "audio port");
    if (!port.has_value ())
      {
        return std::unexpected (port.error ());
      }
    return AudioPortParam{ port.value (), str };
  }

  /**
   * Takes a live port; the UUID string reported in results is derived
   * from the port itself.
   */
  static std::expected<AudioPortParam, Refusal>
  from_value (dsp::AudioPort * port)
  {
    if (port == nullptr)
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "the audio port is required" });
      }
    return AudioPortParam{
      port, uuid_to_string (type_safe::get (port->get_uuid ()))
    };
  }

  dsp::AudioPort * value () const { return port_; }

  /** The UUID string identifying the port in reports. */
  const std::string &uuid_string () const { return uuid_; }

private:
  explicit AudioPortParam (dsp::AudioPort * port, std::string uuid)
      : port_ (port), uuid_ (std::move (uuid))
  {
  }
  dsp::AudioPort * port_;
  std::string      uuid_;
};

/**
 * A required parameter identifying a port of any type by its UUID.
 *
 * Parses the UUID and resolves it against the object registry; a UUID
 * that does not name a registered port is refused.
 */
class PortParam
{
public:
  using ValueType = dsp::Port *;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    return {
      { "type",   "string" },
      { "format", "uuid"   },
    };
  }

  static std::expected<PortParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &env)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    if (!value.is_string ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            "expected the port UUID as a string" });
      }
    const auto str = value.get<std::string> ();
    auto       port =
      resolve_registry_object<dsp::Port> (env.object_registry (), str, "port");
    if (!port.has_value ())
      {
        return std::unexpected (port.error ());
      }
    return PortParam{ port.value (), str };
  }

  /**
   * Takes a live port; the UUID string reported in results is derived
   * from the port itself.
   */
  static std::expected<PortParam, Refusal> from_value (dsp::Port * port)
  {
    if (port == nullptr)
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "the port is required" });
      }
    return PortParam{
      port, uuid_to_string (type_safe::get (port->get_uuid ()))
    };
  }

  dsp::Port * value () const { return port_; }

  /** The UUID string identifying the port in reports. */
  const std::string &uuid_string () const { return uuid_; }

private:
  explicit PortParam (dsp::Port * port, std::string uuid)
      : port_ (port), uuid_ (std::move (uuid))
  {
  }
  dsp::Port * port_;
  std::string uuid_;
};

/**
 * A required parameter identifying a processor parameter by its project
 * UUID.
 *
 * Parses the UUID and resolves it against the object registry; a UUID
 * that does not name a registered processor parameter is refused.
 */
class ProcessorParameterParam
{
public:
  using ValueType = dsp::ProcessorParameter *;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    return {
      { "type",   "string" },
      { "format", "uuid"   },
    };
  }

  static std::expected<ProcessorParameterParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &env)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    if (!value.is_string ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            "expected the parameter UUID as a string" });
      }
    const auto str = value.get<std::string> ();
    auto       parameter = resolve_registry_object<dsp::ProcessorParameter> (
      env.object_registry (), str, "processor parameter");
    if (!parameter.has_value ())
      {
        return std::unexpected (parameter.error ());
      }
    return ProcessorParameterParam{ parameter.value (), str };
  }

  /**
   * Takes a live parameter; the UUID string reported in results is
   * derived from the parameter itself.
   */
  static std::expected<ProcessorParameterParam, Refusal>
  from_value (dsp::ProcessorParameter * parameter)
  {
    if (parameter == nullptr)
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "the parameter is required" });
      }
    return ProcessorParameterParam{
      parameter, uuid_to_string (type_safe::get (parameter->get_uuid ()))
    };
  }

  dsp::ProcessorParameter * value () const { return parameter_; }

  /** The UUID string identifying the parameter in reports. */
  const std::string &uuid_string () const { return uuid_; }

private:
  explicit ProcessorParameterParam (
    dsp::ProcessorParameter * parameter,
    std::string               uuid)
      : parameter_ (parameter), uuid_ (std::move (uuid))
  {
  }
  dsp::ProcessorParameter * parameter_;
  std::string               uuid_;
};

/**
 * A required parameter identifying a track by its project UUID.
 *
 * Parses the UUID and resolves it against the project's track collection;
 * a UUID that does not name a track in the project is refused.
 */
class TrackParam
{
public:
  using ValueType = structure::tracks::Track *;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    return {
      { "type",   "string" },
      { "format", "uuid"   },
    };
  }

  static std::expected<TrackParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &env)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    if (!value.is_string ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            "expected the track UUID as a string" });
      }
    const auto str = value.get<std::string> ();
    const auto uuid = parse_uuid (str);
    if (!uuid.has_value ())
      {
        return std::unexpected (uuid.error ());
      }
    auto * track = env.find_track (*uuid);
    if (track == nullptr)
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::NotFound,
            fmt::format ("no track with UUID {}", str) });
      }
    return TrackParam{ track, str };
  }

  /**
   * Takes a live track; the UUID string reported in results is derived
   * from the track itself.
   */
  static std::expected<TrackParam, Refusal>
  from_value (structure::tracks::Track * track)
  {
    if (track == nullptr)
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "the track is required" });
      }
    return TrackParam{
      track, uuid_to_string (type_safe::get (track->get_uuid ()))
    };
  }

  structure::tracks::Track * value () const { return track_; }

  /** The UUID string identifying the track in reports. */
  const std::string &uuid_string () const { return uuid_; }

private:
  explicit TrackParam (structure::tracks::Track * track, std::string uuid)
      : track_ (track), uuid_ (std::move (uuid))
  {
  }
  structure::tracks::Track * track_;
  std::string                uuid_;
};

/**
 * A required parameter naming a selection scope by its wire name, for
 * example "midi_editor".
 */
class SelectionScopeParam
{
public:
  using ValueType = SelectionScope;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    auto names = nlohmann::json::array ();
    for (const auto scope : kSelectionScopes)
      {
        names.push_back (std::string (to_string (scope)));
      }
    return {
      { "type", "string"          },
      { "enum", std::move (names) },
    };
  }

  static std::expected<SelectionScopeParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    std::string allowed_names;
    for (const auto scope : kSelectionScopes)
      {
        if (!allowed_names.empty ())
          {
            allowed_names += ", ";
          }
        allowed_names += to_string (scope);
      }
    if (!value.is_string ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            fmt::format (
              "expected a scope (one of: {}), got {}", allowed_names,
              value.dump ()) });
      }
    const auto scope = selection_scope_from_string (value.get<std::string> ());
    if (!scope.has_value ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            fmt::format (
              "'{}' is not one of: {}", value.get<std::string> (),
              allowed_names) });
      }
    return SelectionScopeParam{ *scope };
  }

  /** Rejects scope values that are not part of the enumeration. */
  static std::expected<SelectionScopeParam, Refusal>
  from_value (SelectionScope scope)
  {
    if (magic_enum::enum_contains (scope))
      {
        return SelectionScopeParam{ scope };
      }
    return std::unexpected (
      Refusal{
        utils::RefusalKind::InvalidParameter,
        "not one of this enumeration's values" });
  }

  SelectionScope value () const { return scope_; }

private:
  explicit SelectionScopeParam (SelectionScope scope) : scope_ (scope) { }
  SelectionScope scope_;
};

/**
 * A parameter that resolves to the selection of @p Scope when the
 * operation runs.
 *
 * The caller supplies no value; any other value is refused. The
 * session's selection provider answers, and a session without one
 * refuses with Unavailable.
 */
template <SelectionScope Scope> class SelectionRef
{
public:
  using ValueType = std::vector<ObjectRef>;

  static constexpr bool is_required () { return false; }

  static nlohmann::json describe ()
  {
    return {
      { "type", "null" },
    };
  }

  static std::expected<SelectionRef, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &env)
  {
    if (!value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            fmt::format (
              "this parameter takes no value: the operation uses the current "
              "{} selection",
              to_string (Scope)) });
      }
    auto items = env.selected_items (Scope);
    if (!items.has_value ())
      {
        return std::unexpected (
          Refusal{ items.error ().kind, items.error ().text.str () });
      }
    return SelectionRef{ std::move (*items) };
  }

  /**
   * Takes the selected objects as they are: a caller that holds the
   * selection passes it directly.
   */
  static std::expected<SelectionRef, Refusal>
  from_value (std::vector<ObjectRef> items)
  {
    return SelectionRef{ std::move (items) };
  }

  /** The selected objects, in view order. */
  std::span<const ObjectRef> items () const { return items_; }

private:
  explicit SelectionRef (std::vector<ObjectRef> items)
      : items_ (std::move (items))
  {
  }
  std::vector<ObjectRef> items_;
};

} // namespace zrythm::operations
