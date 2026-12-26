// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <concepts>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "utils/format_qt.h"

#include "dsp/chord_descriptor.h"
#include "dsp/curve.h"
#include "dsp/midi_file.h"
#include "dsp/parameter.h"
#include "dsp/port.h"
#include "dsp/tick_types.h"
#include "plugins/plugin_group.h"
#include "plugins/plugin_identity.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/audio_function.h"
#include "structure/arrangement/automation_function.h"
#include "structure/arrangement/editor_function_param.h"
#include "structure/arrangement/midi_function.h"
#include "structure/scenes/clip_slot.h"
#include "structure/tracks/automation_track.h"
#include "structure/tracks/channel_send.h"
#include "structure/tracks/track.h"
#include "structure/tracks/track_lane.h"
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
#include <fmt/ranges.h>
#include <nlohmann/json.hpp>
#include <type_safe/strong_typedef.hpp>

namespace zrythm::structure::tracks
{
class Track;
}

namespace zrythm::plugins
{
class Plugin;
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
 * Returns the UUID of @p object in the string form used in reports.
 *
 * @p object has `get_uuid ()`.
 */
template <typename T>
  requires requires (const T &object) { object.get_uuid (); }
std::string
uuid_to_string (const T &object)
{
  return uuid_to_string (type_safe::get (object.get_uuid ()));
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
 * Parses @p value as an integer between @p min and @p max, both
 * inclusive.
 *
 * @p what names the value in the reason of a refusal. A value that is
 * not an integer is refused with InvalidParameter, one outside the
 * bounds with OutOfRange.
 */
[[nodiscard]] inline std::expected<int, Refusal>
parse_bounded_integer (
  const nlohmann::json &value,
  std::string_view      what,
  std::int64_t          min,
  std::int64_t          max)
{
  if (!value.is_number_integer () && !value.is_number_unsigned ())
    {
      return std::unexpected (
        Refusal{
          utils::RefusalKind::InvalidParameter,
          fmt::format ("expected {} between {} and {}", what, min, max) });
    }
  const auto out_of_range = [&] {
    return std::unexpected (
      Refusal{
        utils::RefusalKind::OutOfRange,
        fmt::format ("{} must be between {} and {}", what, min, max) });
  };
  // The range check runs on the 64-bit value; the narrowing to int
  // comes after it
  if (value.is_number_unsigned ())
    {
      // a number above INT64_MAX would wrap in the conversion to int64
      const auto number = value.get<std::uint64_t> ();
      if (max < 0 || number > static_cast<std::uint64_t> (max))
        {
          return out_of_range ();
        }
      return static_cast<int> (number);
    }
  const auto number = value.get<std::int64_t> ();
  if (number < min || number > max)
    {
      return out_of_range ();
    }
  return static_cast<int> (number);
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
 * A required color parameter given as a 6-digit hex string ("#rrggbb").
 */
class HexColorParam
{
public:
  using ValueType = utils::Color;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    return {
      { "type",    "string"            },
      { "pattern", "^#[0-9a-fA-F]{6}$" },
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
      str.size () == 7 && str[0] == '#'
      && std::ranges::all_of (str.substr (1), digit);
    if (!valid)
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            fmt::format ("invalid color '{}': expected \"#rrggbb\"", str) });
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

namespace detail
{

/** The spellings of a sharp note besides its enumerator name. */
struct NoteSpellings
{
  dsp::MusicalNote                note{};
  std::array<std::string_view, 2> spellings;
};

/** The spellings of each sharp note: with the sharp sign, and as the
 * flat of the note above it. */
inline constexpr NoteSpellings kSharpNoteSpellings[]{
  { .note = dsp::MusicalNote::CSharp, .spellings = { "C#", "Db" } },
  { .note = dsp::MusicalNote::DSharp, .spellings = { "D#", "Eb" } },
  { .note = dsp::MusicalNote::FSharp, .spellings = { "F#", "Gb" } },
  { .note = dsp::MusicalNote::GSharp, .spellings = { "G#", "Ab" } },
  { .note = dsp::MusicalNote::ASharp, .spellings = { "A#", "Bb" } },
};

/** The other spellings of @p note; a natural note has none. */
inline std::span<const std::string_view>
other_spellings_of (dsp::MusicalNote note)
{
  for (const auto &spellings : kSharpNoteSpellings)
    {
      if (spellings.note == note)
        {
          return spellings.spellings;
        }
    }
  return {};
}

/** The note that @p name spells: an enumerator name or one of the other
 * spellings of a sharp note. */
inline std::optional<dsp::MusicalNote>
parse_note_name (std::string_view name)
{
  const auto note = magic_enum::enum_cast<dsp::MusicalNote> (name);
  if (note.has_value ())
    {
      return note;
    }
  for (const auto &spellings : kSharpNoteSpellings)
    {
      if (std::ranges::contains (spellings.spellings, name))
        {
          return spellings.note;
        }
    }
  return std::nullopt;
}

} // namespace detail

/**
 * A required parameter for a note of the chromatic scale. The note is
 * given as its enumerator name (for example "CSharp"), as a sharp note
 * with the sharp sign ("C#") or as a flat ("Db"); every spelling of a
 * note gives that note.
 */
class MusicalNoteParam
{
public:
  using ValueType = dsp::MusicalNote;

  static constexpr bool is_required () { return true; }

  /** Every spelling the parameter takes: each note name followed by
   * the other spellings of that note. */
  static std::vector<std::string_view> accepted_names ()
  {
    std::vector<std::string_view> names;
    for (const auto &entry : magic_enum::enum_entries<dsp::MusicalNote> ())
      {
        names.push_back (entry.second);
        for (const auto spelling : detail::other_spellings_of (entry.first))
          {
            names.push_back (spelling);
          }
      }
    return names;
  }

  static nlohmann::json describe ()
  {
    auto names = nlohmann::json::array ();
    for (const auto name : accepted_names ())
      {
        names.push_back (std::string (name));
      }
    return {
      { "type", "string"          },
      { "enum", std::move (names) },
    };
  }

  static std::expected<MusicalNoteParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    const auto allowed_names =
      fmt::format ("{}", fmt::join (accepted_names (), ", "));
    if (!value.is_string ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            fmt::format (
              "expected a note name (one of: {}), got {}", allowed_names,
              value.dump ()) });
      }
    const auto name = value.get<std::string> ();
    const auto note = detail::parse_note_name (name);
    if (!note.has_value ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            fmt::format ("'{}' is not one of: {}", name, allowed_names) });
      }
    return MusicalNoteParam{ *note };
  }

  /** Rejects a value that is not one of the notes. */
  static std::expected<MusicalNoteParam, Refusal>
  from_value (dsp::MusicalNote note)
  {
    if (magic_enum::enum_contains (note))
      {
        return MusicalNoteParam{ note };
      }
    return std::unexpected (
      Refusal{
        utils::RefusalKind::InvalidParameter,
        "not one of the notes of the chromatic scale" });
  }

  dsp::MusicalNote value () const { return note_; }

private:
  explicit MusicalNoteParam (dsp::MusicalNote note) : note_ (note) { }
  dsp::MusicalNote note_;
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
    const auto number =
      parse_bounded_integer (value, "the limit", minimum, maximum);
    if (!number.has_value ())
      {
        return std::unexpected (number.error ());
      }
    return from_value (*number);
  }

  /** Validates a value directly, with the same range as parse(). */
  static std::expected<LimitParam, Refusal> from_value (int value)
  {
    if (value < minimum || value > maximum)
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::OutOfRange,
            fmt::format (
              "the limit must be between {} and {}", minimum, maximum) });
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

/** A required curviness of a curve, from -1 (tilting downwards) to 1
 * (tilting upwards); 0 is a straight line. */
using CurvinessParam = BoundedFloatParam<-1.0, 1.0>;

/**
 * The largest position, on the timeline or inside a clip, that a
 * parameter takes, in ticks.
 */
inline constexpr double kMaxTicks = 1e12;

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
    if (value < Tick{ units::ticks (Min) } || value > Tick{ units::ticks (Max) })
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
 * A required number of ticks that an arranger object lasts: from the
 * smallest length of an arranger object to the largest position a
 * parameter takes. A quarter note is 960 ticks.
 */
class TickLengthParam
{
public:
  using ValueType = units::precise_tick_t;

  /** Smallest and largest length, in ticks. */
  static constexpr double kMin = structure::arrangement::kMinArrangerObjectTicks;
  static constexpr double kMax = kMaxTicks;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    return {
      { "type",    "number" },
      { "minimum", kMin     },
      { "maximum", kMax     },
    };
  }

  static std::expected<TickLengthParam, Refusal>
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
    return from_value (units::ticks (value.get<double> ()));
  }

  /** Validates a value directly, with the same bounds as parse(). */
  static std::expected<TickLengthParam, Refusal>
  from_value (units::precise_tick_t value)
  {
    if (value < units::ticks (kMin) || value > units::ticks (kMax))
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::OutOfRange,
            fmt::format ("must be between {} and {} ticks", kMin, kMax) });
      }
    return TickLengthParam{ value };
  }

  units::precise_tick_t value () const { return value_; }

private:
  explicit TickLengthParam (units::precise_tick_t value) : value_ (value) { }
  units::precise_tick_t value_;
};

/**
 * A required number of ticks to move arranger objects by, from minus
 * to plus the largest position a parameter takes. A quarter note is
 * 960 ticks.
 */
class TickDeltaParam
{
public:
  using ValueType = units::precise_tick_t;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    return {
      { "type",    "number"   },
      { "minimum", -kMaxTicks },
      { "maximum", kMaxTicks  },
    };
  }

  static std::expected<TickDeltaParam, Refusal>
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
    return from_value (units::ticks (value.get<double> ()));
  }

  /** Validates a value directly, with the same bounds as parse(). */
  static std::expected<TickDeltaParam, Refusal>
  from_value (units::precise_tick_t value)
  {
    if (value < units::ticks (-kMaxTicks) || value > units::ticks (kMaxTicks))
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::OutOfRange,
            fmt::format (
              "must be between {} and {} ticks", -kMaxTicks, kMaxTicks) });
      }
    return TickDeltaParam{ value };
  }

  units::precise_tick_t value () const { return value_; }

private:
  explicit TickDeltaParam (units::precise_tick_t value) : value_ (value) { }
  units::precise_tick_t value_;
};

/**
 * A position on the timeline, in ticks.
 *
 * A quarter note is 960 ticks.
 */
using TimelineTicksParam = TickParam<dsp::TimelineTick, 0.0, kMaxTicks>;

/**
 * A position inside a clip, in ticks from the start of the clip.
 *
 * A quarter note is 960 ticks.
 */
using ContentTicksParam = TickParam<dsp::ContentTick, 0.0, kMaxTicks>;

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

/** Longest path an operation accepts, in bytes. */
inline constexpr std::size_t kMaxPathBytes = 4096;

/**
 * A required integer parameter with inclusive bounds.
 */
template <std::int64_t Min, std::int64_t Max> class BoundedIntParam
{
public:
  using ValueType = int;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    return {
      { "type",    "integer" },
      { "minimum", Min       },
      { "maximum", Max       },
    };
  }

  static std::expected<BoundedIntParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    const auto number = parse_bounded_integer (value, "an integer", Min, Max);
    if (!number.has_value ())
      {
        return std::unexpected (number.error ());
      }
    return from_value (*number);
  }

  /** Validates a value directly, with the same bounds as parse(). */
  static std::expected<BoundedIntParam, Refusal> from_value (int value)
  {
    if (value < Min || value > Max)
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::OutOfRange,
            fmt::format ("must be between {} and {}", Min, Max) });
      }
    return BoundedIntParam{ value };
  }

  int value () const { return value_; }

private:
  explicit BoundedIntParam (int value) : value_ (value) { }
  int value_;
};

/** A position inside a container, counting from 0. */
using IndexParam = BoundedIntParam<0, (std::numeric_limits<int>::max) ()>;

/** A required number of beats per bar of a time signature. */
using TimeSignatureNumeratorParam = BoundedIntParam<1, 255>;
/** A required note value of one beat of a time signature. */
using TimeSignatureDenominatorParam = BoundedIntParam<1, 128>;

/** A half-open content range inside a clip, in ticks from the clip's start. */
struct ContentTickRange
{
  dsp::ContentTick start;
  dsp::ContentTick end;
};

namespace detail
{

/**
 * The value of @p inner in the value type of its parameter type: the
 * value itself, or, for an array parameter, its values in their
 * container.
 */
template <ParamType Inner>
typename Inner::ValueType
value_of (const Inner &inner)
{
  using Value = typename Inner::ValueType;
  if constexpr (std::constructible_from<Value, decltype (inner.value ())>)
    {
      return Value (inner.value ());
    }
  else
    {
      return inner.value () | std::ranges::to<Value> ();
    }
}

} // namespace detail

/**
 * An optional parameter: the caller may leave out the value of @p Inner.
 *
 * The schema is that of @p Inner. A value a caller gives is validated
 * by @p Inner; an absent value is an empty optional.
 */
template <ParamType Inner> class OptionalParam
{
public:
  using ValueType = std::optional<typename Inner::ValueType>;

  static constexpr bool is_required () { return false; }

  static nlohmann::json describe () { return Inner::describe (); }

  static std::expected<OptionalParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &env)
  {
    if (value.is_null ())
      {
        return OptionalParam{ std::nullopt };
      }
    auto inner = Inner::parse (value, env);
    if (!inner.has_value ())
      {
        return std::unexpected (inner.error ());
      }
    return OptionalParam{ detail::value_of (*inner) };
  }

  /**
   * Validates the given values directly. An empty optional is an
   * absent value.
   */
  static std::expected<OptionalParam, Refusal> from_value (ValueType value)
  {
    if (!value.has_value ())
      {
        return OptionalParam{ std::nullopt };
      }
    auto inner = Inner::from_value (std::move (*value));
    if (!inner.has_value ())
      {
        return std::unexpected (inner.error ());
      }
    return OptionalParam{ detail::value_of (*inner) };
  }

  /** The value, or an empty optional when the caller gave none. */
  const ValueType &value () const { return value_; }

private:
  explicit OptionalParam (ValueType value) : value_ (std::move (value)) { }
  ValueType value_;
};

/**
 * A required parameter holding between @p Min and @p Max values, each
 * one a value of @p Element.
 *
 * The reason of an element's refusal starts with the index of the
 * element.
 */
template <ParamType Element, std::size_t Min, std::size_t Max> class ArrayParam
{
public:
  using ValueType = std::vector<typename Element::ValueType>;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    return {
      { "type",     "array"              },
      { "items",    Element::describe () },
      { "minItems", Min                  },
      { "maxItems", Max                  },
    };
  }

  static std::expected<ArrayParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &env)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    if (!value.is_array ())
      {
        return std::unexpected (
          Refusal{ utils::RefusalKind::InvalidParameter, "expected an array" });
      }
    ValueType items;
    for (const auto &element : value)
      {
        auto parsed = Element::parse (element, env);
        if (!parsed.has_value ())
          {
            return std::unexpected (with_index (parsed.error (), items.size ()));
          }
        items.push_back (parsed->value ());
      }
    return finish (std::move (items));
  }

  /** Validates the given values directly, with the same rules as parse(). */
  static std::expected<ArrayParam, Refusal> from_value (ValueType value)
  {
    ValueType items;
    for (const auto index : std::views::iota (0uz, value.size ()))
      {
        auto parsed = Element::from_value (std::move (value[index]));
        if (!parsed.has_value ())
          {
            return std::unexpected (with_index (parsed.error (), items.size ()));
          }
        items.push_back (parsed->value ());
      }
    return finish (std::move (items));
  }

  /** The values, in the order the caller gave them. */
  std::span<const typename Element::ValueType> value () const { return items_; }

private:
  static Refusal with_index (Refusal refusal, std::size_t index)
  {
    refusal.reason = fmt::format ("element {}: {}", index, refusal.reason);
    return refusal;
  }

  static std::expected<ArrayParam, Refusal> finish (ValueType &&items)
  {
    if (items.size () < Min || items.size () > Max)
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::OutOfRange,
            fmt::format ("must hold between {} and {} elements", Min, Max) });
      }
    return ArrayParam{ std::move (items) };
  }

  explicit ArrayParam (ValueType items) : items_ (std::move (items)) { }
  ValueType items_;
};

namespace detail
{

/** A position inside a clip, from its start to the tick bound. */
using ClipTicks = TickParam<dsp::ContentTick, 0.0, kMaxTicks>;

/**
 * Returns when @p end, the end of the @p what, lies within the
 * largest position a parameter takes, or OutOfRange when it lies past
 * it.
 */
inline std::expected<void, Refusal>
check_end (units::precise_tick_t end, std::string_view what)
{
  if (end > units::ticks (kMaxTicks))
    {
      return std::unexpected (
        Refusal{
          utils::RefusalKind::OutOfRange,
          fmt::format (
            "the end of the {} must be at most {} ticks", what, kMaxTicks) });
    }
  return {};
}

/**
 * The end of the @p what that starts at @p start and lasts @p length,
 * or the refusal of check_end() when the end lies past the tick
 * bound.
 */
[[nodiscard]] inline std::expected<units::precise_tick_t, Refusal>
bounded_end (
  units::precise_tick_t start,
  units::precise_tick_t length,
  std::string_view      what)
{
  const auto end = start + length;
  if (const auto checked = check_end (end, what); !checked.has_value ())
    {
      return std::unexpected (checked.error ());
    }
  return end;
}

/** The name of the enumerator @p value, as a parameter takes it. */
template <typename Enum>
  requires std::is_enum_v<Enum>
inline std::string
enum_name_of (Enum value)
{
  return std::string (magic_enum::enum_name (value));
}

/** The inversions a chord takes, from the lowest to the highest. */
struct InversionRange
{
  int lowest;
  int highest;
};

/** The inversions the chord with @p root_note, @p chord_type and @p
 * chord_accent takes. */
inline InversionRange
inversion_range_of (
  dsp::MusicalNote root_note,
  dsp::ChordType   chord_type,
  dsp::ChordAccent chord_accent)
{
  const dsp::ChordDescriptor chord (root_note, chord_type, chord_accent, 0);
  return { .lowest = chord.minInversion (), .highest = chord.maxInversion () };
}

/**
 * Returns when the chord with @p root_note, @p chord_type and @p
 * chord_accent accepts @p inversion, or OutOfRange when the inversion
 * lies outside the range of the chord; the reason names that range.
 */
inline std::expected<void, Refusal>
check_signed_chord_inversion (
  dsp::MusicalNote root_note,
  dsp::ChordType   chord_type,
  dsp::ChordAccent chord_accent,
  int              inversion)
{
  const auto range = inversion_range_of (root_note, chord_type, chord_accent);
  if (inversion < range.lowest || inversion > range.highest)
    {
      return std::unexpected (
        Refusal{
          utils::RefusalKind::OutOfRange,
          fmt::format (
            "inversion must be between {} and {} for this chord", range.lowest,
            range.highest) });
    }
  return {};
}

/** The refusal of @p result, or no value when @p result holds one. */
template <typename T>
std::optional<Refusal>
refusal_of (const std::expected<T, Refusal> &result)
{
  if (result.has_value ())
    {
      return std::nullopt;
    }
  return result.error ();
}

/** One field of an object a parameter takes. */
struct ObjectField
{
  std::string_view name;
  nlohmann::json   schema;
  /** Whether the caller must supply the field. */
  bool required = true;
};

/** The schema of an object with the fields @p fields. */
inline nlohmann::json
object_schema (std::span<const ObjectField> fields)
{
  auto properties = nlohmann::json::object ();
  auto required = nlohmann::json::array ();
  for (const auto &field : fields)
    {
      properties[std::string (field.name)] = field.schema;
      if (field.required)
        {
          required.push_back (std::string (field.name));
        }
    }
  return nlohmann::json::object (
    {
      { "type",       "object"               },
      { "properties", std::move (properties) },
      { "required",   std::move (required)   }
  });
}

/**
 * The schema of an object with a required "kind" field equal to @p kind,
 * optional @p extra_fields, @p description, and no unknown fields.
 */
inline nlohmann::json
object_schema_with_kind (
  std::string_view             kind,
  std::string_view             description,
  std::span<const ObjectField> extra_fields = {})
{
  std::vector<ObjectField> fields;
  fields.reserve (extra_fields.size () + 1);
  fields.push_back (
    ObjectField{
      .name = "kind",
      .schema = nlohmann::json::object (
        { { "type", "string" },
                                          { "enum", nlohmann::json::array ({ std::string (kind) }) } }
           ),
      .required = true
  });
  fields.append_range (extra_fields);
  auto schema = object_schema (fields);
  schema["description"] = std::string (description);
  schema["additionalProperties"] = false;
  return schema;
}

/**
 * Returns an InvalidParameter refusal when @p object carries a key not in
 * @p allowed, or std::nullopt when every key is allowed.
 */
inline std::optional<Refusal>
reject_unknown_fields (
  const nlohmann::json             &object,
  std::span<const std::string_view> allowed)
{
  for (const auto &[key, _] : object.items ())
    {
      if (!std::ranges::contains (allowed, std::string_view{ key }))
        {
          return Refusal{
            utils::RefusalKind::InvalidParameter,
            fmt::format ("unknown field '{}'", key)
          };
        }
    }
  return std::nullopt;
}

/**
 * Reads the fields of an object a parameter takes, in the order the
 * parameter asks for them, and keeps the first refusal.
 */
class ObjectReader
{
public:
  ObjectReader (const nlohmann::json &object, const OperationEnvironment &env)
      : object_ (object), env_ (env)
  {
  }

  /**
   * The value of the field @p name, parsed with @p Field. A required
   * field that is missing, or a value @p Field refuses, is the first
   * refusal; a field read after a refusal answers a default value.
   */
  template <ParamType Field>
  typename Field::ValueType read (std::string_view name)
  {
    using Value = typename Field::ValueType;
    if (failure_.has_value ())
      {
        return Value{};
      }
    const auto key = std::string (name);
    const bool supplied = object_.contains (key);
    if (!supplied && Field::is_required ())
      {
        failure_ = Refusal{
          utils::RefusalKind::MissingParameter,
          fmt::format ("the field '{}' is required", name)
        };
        return Value{};
      }
    const auto parsed =
      Field::parse (supplied ? object_.at (key) : nlohmann::json{}, env_);
    if (!parsed.has_value ())
      {
        failure_ = Refusal{
          parsed.error ().kind,
          fmt::format ("the field '{}': {}", name, parsed.error ().reason)
        };
        return Value{};
      }
    return parsed->value ();
  }

  /** The first refusal, when a field is missing or was refused. */
  [[nodiscard]] std::optional<Refusal> failure () const { return failure_; }

private:
  const nlohmann::json       &object_;
  const OperationEnvironment &env_;
  std::optional<Refusal>      failure_;
};

using structure::arrangement::ParamSpec;
using structure::arrangement::ParamValue;

/**
 * The name of a function kind on the wire: its id with each '-'
 * replaced by '_'.
 */
inline std::string
function_wire_name (std::string_view id)
{
  std::string name (id);
  std::ranges::replace (name, '-', '_');
  return name;
}

/// The names of the choices of @p spec, joined with ", ".
inline std::string
choice_names_of (const ParamSpec &spec)
{
  return fmt::format (
    "{}",
    fmt::join (
      spec.choices | std::views::transform (&ParamSpec::Choice::name), ", "));
}

/// The value domain of @p spec as a JSON Schema fragment.
inline nlohmann::json
function_param_schema (const ParamSpec &spec)
{
  switch (spec.kind)
    {
    case ParamSpec::Kind::Integer:
      return {
        { "type",    "integer"                                },
        { "minimum", static_cast<std::int64_t> (spec.minimum) },
        { "maximum", static_cast<std::int64_t> (spec.maximum) },
      };
    case ParamSpec::Kind::Double:
      return {
        { "type",    "number"     },
        { "minimum", spec.minimum },
        { "maximum", spec.maximum },
      };
    case ParamSpec::Kind::Boolean:
      return {
        { "type", "boolean" }
      };
    case ParamSpec::Kind::Choice:
      {
        auto names = nlohmann::json::array ();
        for (const auto &choice : spec.choices)
          {
            names.push_back (std::string (choice.name));
          }
        return {
          { "type", "string"          },
          { "enum", std::move (names) },
        };
      }
    }
  std::unreachable ();
}

/// The value @p value of the domain of @p spec as JSON: the value of a
/// Choice parameter is the name of its choice.
inline nlohmann::json
function_param_value (const ParamSpec &spec, const ParamValue &value)
{
  if (spec.kind == ParamSpec::Kind::Choice)
    {
      const auto choice = std::ranges::find (
        spec.choices, std::get<int> (value), &ParamSpec::Choice::value);
      assert (choice != spec.choices.end ());
      return std::string (
        choice != spec.choices.end () ? choice->name : std::string_view{});
    }
  return std::visit (
    [] (const auto &number) { return nlohmann::json (number); }, value);
}

/// The default value of @p spec as JSON.
inline nlohmann::json
function_param_default (const ParamSpec &spec)
{
  return function_param_value (spec, spec.default_value);
}

/// The refusal of @p number lying outside the bounds of @p spec, or no
/// value when it lies within them.
inline std::optional<Refusal>
range_refusal (const ParamSpec &spec, double number)
{
  if (number >= spec.minimum && number <= spec.maximum)
    {
      return std::nullopt;
    }
  return Refusal{
    utils::RefusalKind::OutOfRange,
    fmt::format ("must be between {} and {}", spec.minimum, spec.maximum)
  };
}

/**
 * Validates @p value against the value domain of @p spec.
 *
 * A value outside the bounds is refused with OutOfRange, a value that
 * is not one of the choices with InvalidParameter.
 */
inline std::expected<ParamValue, Refusal>
validate_function_param_value (const ParamSpec &spec, const ParamValue &value)
{
  switch (spec.kind)
    {
    case ParamSpec::Kind::Integer:
      {
        const int number = std::get<int> (value);
        if (const auto refusal = range_refusal (spec, number))
          {
            return std::unexpected (*refusal);
          }
        return value;
      }
    case ParamSpec::Kind::Double:
      {
        const double number = std::get<double> (value);
        if (const auto refusal = range_refusal (spec, number))
          {
            return std::unexpected (*refusal);
          }
        return value;
      }
    case ParamSpec::Kind::Boolean:
      return value;
    case ParamSpec::Kind::Choice:
      {
        const int number = std::get<int> (value);
        if (!std::ranges::contains (
              spec.choices, number, &ParamSpec::Choice::value))
          {
            return std::unexpected (
              Refusal{
                utils::RefusalKind::InvalidParameter,
                fmt::format (
                  "{} is not one of: {}", number, choice_names_of (spec)) });
          }
        return value;
      }
    }
  std::unreachable ();
}

/**
 * Reads the JSON @p value as a value of the domain of @p spec.
 *
 * A value of another JSON type is refused with InvalidParameter, a
 * value outside the domain as validate_function_param_value() refuses
 * it.
 */
inline std::expected<ParamValue, Refusal>
parse_function_param_value (const ParamSpec &spec, const nlohmann::json &value)
{
  switch (spec.kind)
    {
    case ParamSpec::Kind::Integer:
      {
        const auto number = parse_bounded_integer (
          value, "an integer", static_cast<std::int64_t> (spec.minimum),
          static_cast<std::int64_t> (spec.maximum));
        if (!number.has_value ())
          {
            return std::unexpected (number.error ());
          }
        return ParamValue{ *number };
      }
    case ParamSpec::Kind::Double:
      {
        if (!value.is_number ())
          {
            return std::unexpected (
              Refusal{
                utils::RefusalKind::InvalidParameter, "expected a number" });
          }
        return validate_function_param_value (
          spec, ParamValue{ value.get<double> () });
      }
    case ParamSpec::Kind::Boolean:
      {
        if (!value.is_boolean ())
          {
            return std::unexpected (
              Refusal{
                utils::RefusalKind::InvalidParameter, "expected true or false" });
          }
        return ParamValue{ value.get<bool> () };
      }
    case ParamSpec::Kind::Choice:
      {
        if (!value.is_string ())
          {
            return std::unexpected (
              Refusal{
                utils::RefusalKind::InvalidParameter,
                fmt::format (
                  "expected a name (one of: {}), got {}",
                  choice_names_of (spec), value.dump ()) });
          }
        const auto name = value.get<std::string> ();
        const auto choice = std::ranges::find (
          spec.choices, std::string_view{ name }, &ParamSpec::Choice::name);
        if (choice == spec.choices.end ())
          {
            return std::unexpected (
              Refusal{
                utils::RefusalKind::InvalidParameter,
                fmt::format (
                  "'{}' is not one of: {}", name, choice_names_of (spec)) });
          }
        return ParamValue{ choice->value };
      }
    }
  std::unreachable ();
}

/// The schema of the function kind @p KindT as an object with a fixed "kind"
/// field and its declared parameters.
template <typename KindT>
nlohmann::json
function_kind_schema ()
{
  auto schema = object_schema_with_kind (
    function_wire_name (KindT::kId), KindT::kDescription);
  for (const auto &param : KindT::params ())
    {
      auto field = function_param_schema (param.spec);
      field["description"] = std::string (param.description.view ());
      field["default"] = function_param_default (param.spec);
      schema["properties"][std::string (param.id.view ())] = std::move (field);
    }
  return schema;
}

/// The schema of the union of every function kind of @p KindVariant,
/// keyed by "kind".
template <typename KindVariant>
nlohmann::json
function_union_schema ()
{
  auto branches = nlohmann::json::array ();
  [&]<std::size_t... Is> (std::index_sequence<Is...>) {
    ((branches.push_back (
        function_kind_schema<std::variant_alternative_t<Is, KindVariant>> ()),
      ...));
  }(std::make_index_sequence<std::variant_size_v<KindVariant>>{});
  return {
    { "anyOf", std::move (branches) }
  };
}

/// The wire names of every function kind of @p KindVariant, in variant
/// order.
template <typename KindVariant>
std::vector<std::string>
function_wire_name_list ()
{
  auto names = std::vector<std::string>{};
  [&]<std::size_t... Is> (std::index_sequence<Is...>) {
    ((names.push_back (
        function_wire_name (std::variant_alternative_t<Is, KindVariant>::kId)),
      ...));
  }(std::make_index_sequence<std::variant_size_v<KindVariant>>{});
  return names;
}

/// The wire names of every function kind of @p KindVariant, joined
/// with ", ".
template <typename KindVariant>
std::string
function_wire_names ()
{
  return fmt::format (
    "{}", fmt::join (function_wire_name_list<KindVariant> (), ", "));
}

/// The schema of a name that selects one of the function kinds of @p
/// KindVariant.
template <typename KindVariant>
nlohmann::json
function_names_schema ()
{
  return {
    { "type", "string"                                                 },
    { "enum", nlohmann::json (function_wire_name_list<KindVariant> ()) },
  };
}

/// The function kind of @p KindVariant with the wire name @p name, if
/// any.
template <typename KindVariant>
std::optional<KindVariant>
function_named (std::string_view name)
{
  std::optional<KindVariant> found;
  [&]<std::size_t... Is> (std::index_sequence<Is...>) {
    ((
      [&] {
        using K = std::variant_alternative_t<Is, KindVariant>;
        if (!found.has_value () && name == function_wire_name (K::kId))
          {
            found.emplace (std::in_place_index<Is>);
          }
      }(),
      ...));
  }(std::make_index_sequence<std::variant_size_v<KindVariant>>{});
  return found;
}

/**
 * Reads the object @p value as the function kind @p KindT.
 *
 * The fields of the object are "kind" and the id of each declared
 * parameter; a parameter whose field is absent or null takes its declared
 * default.
 */
template <typename KindT>
std::expected<KindT, Refusal>
parse_function_kind (const nlohmann::json &value)
{
  const auto params = KindT::params ();

  auto allowed = std::vector<std::string_view>{ "kind" };
  allowed.append_range (
    params | std::views::transform ([] (const auto &param) {
      return param.id.view ();
    }));
  if (const auto refusal = reject_unknown_fields (value, allowed))
    {
      return std::unexpected (*refusal);
    }

  KindT fn;
  for (const auto &param : params)
    {
      const auto key = std::string (param.id.view ());
      if (!value.contains (key) || value.at (key).is_null ())
        {
          param.set (fn, param.spec.default_value);
          continue;
        }
      const auto parsed =
        parse_function_param_value (param.spec, value.at (key));
      if (!parsed.has_value ())
        {
          return std::unexpected (
            Refusal{
              parsed.error ().kind,
              fmt::format ("the field '{}': {}", key, parsed.error ().reason) });
        }
      param.set (fn, *parsed);
    }
  return fn;
}

/// Reads the "kind" field of @p value, which names a function kind.
inline std::expected<std::string, Refusal>
read_function_kind_name (const nlohmann::json &value)
{
  if (value.is_null ())
    {
      return std::unexpected (
        Refusal{
          utils::RefusalKind::MissingParameter, "this parameter is required" });
    }
  if (!value.is_object ())
    {
      return std::unexpected (
        Refusal{
          utils::RefusalKind::InvalidParameter,
          "expected an object with a 'kind' field" });
    }
  if (!value.contains ("kind") || value.at ("kind").is_null ())
    {
      return std::unexpected (
        Refusal{
          utils::RefusalKind::MissingParameter, "the field 'kind' is required" });
    }
  if (!value.at ("kind").is_string ())
    {
      return std::unexpected (
        Refusal{
          utils::RefusalKind::InvalidParameter,
          "the field 'kind' must be a string" });
    }
  return value.at ("kind").get<std::string> ();
}

/**
 * Reads the object @p value as the function kind of @p KindVariant
 * that its "kind" field names.
 */
template <typename KindVariant>
std::expected<KindVariant, Refusal>
parse_function_variant (const nlohmann::json &value)
{
  const auto name = read_function_kind_name (value);
  if (!name.has_value ())
    {
      return std::unexpected (name.error ());
    }

  std::expected<KindVariant, Refusal> result = std::unexpected (
    Refusal{
      utils::RefusalKind::InvalidParameter,
      fmt::format (
        "'{}' is not one of: {}", *name, function_wire_names<KindVariant> ()) });
  bool matched = false;
  [&]<std::size_t... Is> (std::index_sequence<Is...>) {
    ((
      [&] {
        using K = std::variant_alternative_t<Is, KindVariant>;
        if (matched || *name != function_wire_name (K::kId))
          {
            return;
          }
        matched = true;
        auto kind = parse_function_kind<K> (value);
        if (kind.has_value ())
          {
            result = KindVariant (std::in_place_index<Is>, std::move (*kind));
          }
        else
          {
            result = std::unexpected (kind.error ());
          }
      }(),
      ...));
  }(std::make_index_sequence<std::variant_size_v<KindVariant>>{});
  return result;
}

/**
 * The refusal of the first parameter of @p fn whose value lies outside
 * its declared domain, or no value when every parameter is valid.
 */
template <typename KindT>
std::optional<Refusal>
function_kind_refusal (const KindT &fn)
{
  for (const auto &param : KindT::params ())
    {
      assert (param.get);
      const auto validated =
        validate_function_param_value (param.spec, param.get (fn));
      if (!validated.has_value ())
        {
          return Refusal{
            validated.error ().kind,
            fmt::format (
              "the field '{}': {}", param.id.view (), validated.error ().reason)
          };
        }
    }
  return std::nullopt;
}

} // namespace detail

/**
 * A required parameter describing one MIDI note of a clip: its pitch
 * (0 to 127), its velocity (0 to 127), its MIDI channel (0 to 15), and
 * its start and its length in ticks from the start of the clip.
 */
class MidiNoteSpecParam
{
public:
  using ValueType = dsp::MidiFile::Note;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    const auto integer = [] (std::int64_t max) {
      return nlohmann::json::object (
        {
          { "type",    "integer" },
          { "minimum", 0         },
          { "maximum", max       }
      });
    };
    const detail::ObjectField fields[]{
      { "pitch",        integer (127)                  },
      { "velocity",     integer (127)                  },
      { "midi_channel", integer (15)                   },
      { "start_ticks",  detail::ClipTicks::describe () },
      { "length_ticks", TickLengthParam::describe ()   },
    };
    return detail::object_schema (fields);
  }

  static std::expected<MidiNoteSpecParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &env)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    if (!value.is_object ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            "expected an object with pitch, velocity, midi_channel, "
            "start_ticks and length_ticks" });
      }
    detail::ObjectReader read{ value, env };
    dsp::MidiFile::Note  note;
    note.pitch =
      static_cast<midi_byte_t> (read.read<BoundedIntParam<0, 127>> ("pitch"));
    note.velocity = static_cast<midi_byte_t> (
      read.read<BoundedIntParam<0, 127>> ("velocity"));
    note.midi_channel = static_cast<std::uint8_t> (
      read.read<BoundedIntParam<0, 15>> ("midi_channel"));
    note.start_ticks =
      read.read<detail::ClipTicks> ("start_ticks").asQuantity ();
    const auto length = read.read<TickLengthParam> ("length_ticks");
    if (const auto refusal = read.failure ())
      {
        return std::unexpected (*refusal);
      }
    note.end_ticks = note.start_ticks + length;
    return from_value (note);
  }

  /**
   * Validates a note directly. Refuses a pitch above 127, a velocity
   * above 127, a channel above 15, a position outside the bounds of
   * the tick parameter, a length outside the bounds of the length
   * parameter and an end past the tick bound.
   */
  static std::expected<MidiNoteSpecParam, Refusal>
  from_value (dsp::MidiFile::Note note)
  {
    if (note.pitch > 127)
      {
        return std::unexpected (
          Refusal{ utils::RefusalKind::OutOfRange, "pitch must be at most 127" });
      }
    if (note.velocity > 127)
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::OutOfRange, "velocity must be at most 127" });
      }
    if (note.midi_channel > 15)
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::OutOfRange, "midi_channel must be at most 15" });
      }
    const auto start =
      detail::ClipTicks::from_value (dsp::ContentTick (note.start_ticks));
    if (!start.has_value ())
      {
        return std::unexpected (start.error ());
      }
    const auto length =
      TickLengthParam::from_value (note.end_ticks - note.start_ticks);
    if (!length.has_value ())
      {
        return std::unexpected (length.error ());
      }
    if (
      const auto checked = detail::check_end (note.end_ticks, "note");
      !checked.has_value ())
      {
        return std::unexpected (checked.error ());
      }
    return MidiNoteSpecParam{ note };
  }

  dsp::MidiFile::Note value () const { return note_; }

private:
  explicit MidiNoteSpecParam (dsp::MidiFile::Note note) : note_ (note) { }
  dsp::MidiFile::Note note_;
};

/** The most notes one call takes. */
inline constexpr std::size_t kMaxNotesPerCall = 100000;

/** The notes of a MIDI clip; at least one. */
using MidiNotesParam = ArrayParam<MidiNoteSpecParam, 1, kMaxNotesPerCall>;

/** A chord object of a chord clip: its position and its chord. */
struct ChordSpec
{
  /** The position of the chord object, in ticks from the start of the clip. */
  units::precise_tick_t ticks{};
  dsp::MusicalNote      root_note{};
  dsp::ChordType        chord_type{};
  dsp::ChordAccent      chord_accent{};
  /** The chord has no bass note when this is empty. */
  std::optional<dsp::MusicalNote> bass_note;
  int                             inversion{};
};

/** Largest inversion a call takes; a chord refuses one above its number of
 * notes. */
inline constexpr int kMaxInversion = 16;

/** A chord inversion from -kMaxInversion to kMaxInversion; a negative value
 * drops the highest note of the chord an octave per step. */
using ChordInversionParam = BoundedIntParam<-kMaxInversion, kMaxInversion>;

/**
 * A required parameter describing one chord object of a clip: its
 * position in ticks from the start of the clip and its chord, with the
 * fields of the chord of chord.add.
 */
class ChordSpecParam
{
public:
  using ValueType = ChordSpec;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    const detail::ObjectField fields[]{
      { "ticks", detail::ClipTicks::describe () },
      { "root_note", MusicalNoteParam::describe () },
      { "chord_type", EnumParam<dsp::ChordType>::describe () },
      { "chord_accent", EnumParam<dsp::ChordAccent>::describe () },
      { "bass_note", MusicalNoteParam::describe (), false },
      { "inversion", ChordInversionParam::describe () },
    };
    return detail::object_schema (fields);
  }

  static std::expected<ChordSpecParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &env)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    if (!value.is_object ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            "expected an object with the fields of a chord object" });
      }
    detail::ObjectReader read{ value, env };
    ChordSpec            chord;
    chord.ticks = read.read<detail::ClipTicks> ("ticks").asQuantity ();
    chord.root_note = read.read<MusicalNoteParam> ("root_note");
    chord.chord_type = read.read<EnumParam<dsp::ChordType>> ("chord_type");
    chord.chord_accent = read.read<EnumParam<dsp::ChordAccent>> ("chord_accent");
    chord.bass_note = read.read<OptionalParam<MusicalNoteParam>> ("bass_note");
    chord.inversion = read.read<ChordInversionParam> ("inversion");
    if (const auto refusal = read.failure ())
      {
        return std::unexpected (*refusal);
      }
    return from_value (std::move (chord));
  }

  /**
   * Validates a chord object directly. Refuses an enumerator outside
   * its enumeration, a position outside the bounds of the tick
   * parameter, an inversion outside -kMaxInversion to kMaxInversion
   * and an inversion outside the range of the chord.
   */
  static std::expected<ChordSpecParam, Refusal> from_value (ChordSpec chord)
  {
    // the first invalid field is the refusal
    const auto refusals = std::array{
      detail::refusal_of (
        detail::ClipTicks::from_value (dsp::ContentTick (chord.ticks))),
      detail::refusal_of (MusicalNoteParam::from_value (chord.root_note)),
      detail::refusal_of (
        EnumParam<dsp::ChordType>::from_value (chord.chord_type)),
      detail::refusal_of (
        EnumParam<dsp::ChordAccent>::from_value (chord.chord_accent)),
      chord.bass_note.has_value ()
        ? detail::refusal_of (MusicalNoteParam::from_value (*chord.bass_note))
        : std::nullopt,
      detail::refusal_of (ChordInversionParam::from_value (chord.inversion)),
      detail::refusal_of (
        detail::check_signed_chord_inversion (
          chord.root_note, chord.chord_type, chord.chord_accent,
          chord.inversion)),
    };
    for (const auto &refusal : refusals)
      {
        if (refusal.has_value ())
          {
            return std::unexpected (*refusal);
          }
      }
    return ChordSpecParam{ std::move (chord) };
  }

  const ChordSpec &value () const { return chord_; }

private:
  explicit ChordSpecParam (ChordSpec chord) : chord_ (std::move (chord)) { }
  ChordSpec chord_;
};

/** One chord pad of the chord pad bank. */
struct ChordPadSpec
{
  dsp::MusicalNote                root_note{};
  dsp::ChordType                  chord_type{};
  dsp::ChordAccent                chord_accent{};
  std::optional<dsp::MusicalNote> bass_note;
  int                             inversion{};
};

/** The most chord pads one call takes. */
inline constexpr std::size_t kMaxChordPadsPerCall = 1000;

/**
 * A required parameter describing one chord pad: its root note, chord
 * type, chord accent, inversion and optional bass note.
 */
class ChordPadSpecParam
{
public:
  using ValueType = ChordPadSpec;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    const detail::ObjectField fields[]{
      { "root_note", MusicalNoteParam::describe () },
      { "chord_type", EnumParam<dsp::ChordType>::describe () },
      { "chord_accent", EnumParam<dsp::ChordAccent>::describe () },
      { "inversion", ChordInversionParam::describe () },
      { "bass_note", MusicalNoteParam::describe (), false },
    };
    return detail::object_schema (fields);
  }

  static std::expected<ChordPadSpecParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &env)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    if (!value.is_object ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            "expected an object with the fields of a chord pad" });
      }
    detail::ObjectReader read{ value, env };
    ChordPadSpec         pad;
    pad.root_note = read.read<MusicalNoteParam> ("root_note");
    pad.chord_type = read.read<EnumParam<dsp::ChordType>> ("chord_type");
    pad.chord_accent = read.read<EnumParam<dsp::ChordAccent>> ("chord_accent");
    pad.inversion = read.read<ChordInversionParam> ("inversion");
    pad.bass_note = read.read<OptionalParam<MusicalNoteParam>> ("bass_note");
    if (const auto refusal = read.failure ())
      {
        return std::unexpected (*refusal);
      }
    return from_value (std::move (pad));
  }

  /**
   * Validates a chord pad directly. Refuses an enumerator outside its
   * enumeration, an inversion outside -kMaxInversion to kMaxInversion
   * and an inversion outside the range of the chord.
   */
  static std::expected<ChordPadSpecParam, Refusal> from_value (ChordPadSpec pad)
  {
    const auto refusals = std::array{
      detail::refusal_of (MusicalNoteParam::from_value (pad.root_note)),
      detail::refusal_of (EnumParam<dsp::ChordType>::from_value (pad.chord_type)),
      detail::refusal_of (
        EnumParam<dsp::ChordAccent>::from_value (pad.chord_accent)),
      detail::refusal_of (ChordInversionParam::from_value (pad.inversion)),
      detail::refusal_of (
        detail::check_signed_chord_inversion (
          pad.root_note, pad.chord_type, pad.chord_accent, pad.inversion)),
      pad.bass_note.has_value ()
        ? detail::refusal_of (MusicalNoteParam::from_value (*pad.bass_note))
        : std::nullopt,
    };
    for (const auto &refusal : refusals)
      {
        if (refusal.has_value ())
          {
            return std::unexpected (*refusal);
          }
      }
    return ChordPadSpecParam{ std::move (pad) };
  }

  const ChordPadSpec &value () const { return pad_; }

private:
  explicit ChordPadSpecParam (ChordPadSpec pad) : pad_ (std::move (pad)) { }
  ChordPadSpec pad_;
};

/** The chord pads of a bank; may be empty. */
using ChordPadSpecsParam =
  ArrayParam<ChordPadSpecParam, 0, kMaxChordPadsPerCall>;

/** An automation point of an automation clip: its position and its value. */
struct AutomationPointSpec
{
  /** The position of the point, in ticks from the start of the clip. */
  units::precise_tick_t ticks{};
  double                value{};
};

/**
 * A required parameter describing one automation point of a clip: its
 * position in ticks from the start of the clip and its value (0 to 1).
 */
class AutomationPointSpecParam
{
public:
  using ValueType = AutomationPointSpec;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    const detail::ObjectField fields[]{
      { "ticks", detail::ClipTicks::describe () },
      { "value", BoundedFloatParam<0.0, 1.0>::describe () },
    };
    return detail::object_schema (fields);
  }

  static std::expected<AutomationPointSpecParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &env)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    if (!value.is_object ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            "expected an object with the fields of an automation point" });
      }
    detail::ObjectReader read{ value, env };
    AutomationPointSpec  point;
    point.ticks = read.read<detail::ClipTicks> ("ticks").asQuantity ();
    point.value = read.read<BoundedFloatParam<0.0, 1.0>> ("value");
    if (const auto refusal = read.failure ())
      {
        return std::unexpected (*refusal);
      }
    return from_value (point);
  }

  /**
   * Validates a point directly. Refuses a position outside the bounds
   * of the tick parameter and a value outside 0 to 1.
   */
  static std::expected<AutomationPointSpecParam, Refusal>
  from_value (AutomationPointSpec point)
  {
    const auto ticks =
      detail::ClipTicks::from_value (dsp::ContentTick (point.ticks));
    if (!ticks.has_value ())
      {
        return std::unexpected (ticks.error ());
      }
    const auto value = BoundedFloatParam<0.0, 1.0>::from_value (point.value);
    if (!value.has_value ())
      {
        return std::unexpected (value.error ());
      }
    return AutomationPointSpecParam{ point };
  }

  AutomationPointSpec value () const { return point_; }

private:
  explicit AutomationPointSpecParam (AutomationPointSpec point) : point_ (point)
  {
  }
  AutomationPointSpec point_;
};

/**
 * A required parameter selecting a function of @p KindVariant and its
 * options, as an object with a @c kind field.
 */
template <typename KindVariant> class FunctionObjectParam
{
public:
  using ValueType = KindVariant;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    return detail::function_union_schema<ValueType> ();
  }

  static std::expected<FunctionObjectParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &)
  {
    auto kind = detail::parse_function_variant<ValueType> (value);
    if (!kind.has_value ())
      {
        return std::unexpected (kind.error ());
      }
    return from_value (std::move (*kind));
  }

  /** Validates a function kind directly, with the same bounds as parse(). */
  static std::expected<FunctionObjectParam, Refusal>
  from_value (ValueType value)
  {
    if (value.valueless_by_exception ())
      {
        return std::unexpected (
          Refusal{ utils::RefusalKind::InvalidParameter, "function is empty" });
      }
    const auto refusal = std::visit (
      [] (const auto &fn) { return detail::function_kind_refusal (fn); }, value);
    if (refusal.has_value ())
      {
        return std::unexpected (*refusal);
      }
    return FunctionObjectParam{ std::move (value) };
  }

  const ValueType &value () const { return function_; }

private:
  explicit FunctionObjectParam (ValueType function)
      : function_ (std::move (function))
  {
  }
  ValueType function_;
};

/** Selects a MIDI editor function and its options. */
using MidiFunctionParam =
  FunctionObjectParam<structure::arrangement::MidiFunction::Kind>;

/** Selects an audio transform function and its options. */
using AudioFunctionParam =
  FunctionObjectParam<structure::arrangement::AudioFunction::Kind>;

/**
 * A required parameter selecting an automation editor function by its wire
 * name, which is the id of one of its kinds with each '-' replaced by '_'.
 */
class AutomationFunctionParam
{
public:
  using ValueType = structure::arrangement::AutomationFunction::Kind;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    return detail::function_names_schema<ValueType> ();
  }

  static std::expected<AutomationFunctionParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    const auto names = detail::function_wire_names<ValueType> ();
    if (!value.is_string ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            fmt::format (
              "expected a name (one of: {}), got {}", names, value.dump ()) });
      }
    const auto str = value.get<std::string> ();
    auto       function = detail::function_named<ValueType> (str);
    if (!function.has_value ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            fmt::format ("'{}' is not one of: {}", str, names) });
      }
    return from_value (std::move (*function));
  }

  /** Accepts any AutomationFunction::Kind alternative. */
  static std::expected<AutomationFunctionParam, Refusal>
  from_value (ValueType value)
  {
    if (value.valueless_by_exception ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            "automation function is empty" });
      }
    return AutomationFunctionParam{ std::move (value) };
  }

  const ValueType &value () const { return function_; }

private:
  explicit AutomationFunctionParam (ValueType function)
      : function_ (std::move (function))
  {
  }
  ValueType function_;
};

/**
 * A required parameter giving a non-empty content range inside a clip, as
 * an object with required `start_ticks` and `end_ticks` fields where
 * `end_ticks > start_ticks`.
 */
class ContentTickRangeParam
{
public:
  using ValueType = ContentTickRange;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    auto start_schema = detail::ClipTicks::describe ();
    start_schema["description"] =
      "Start of the range in ticks from the start of the clip; "
      "960 ticks per quarter note";
    auto end_schema = detail::ClipTicks::describe ();
    end_schema["description"] =
      "End of the range in ticks from the start of the clip (exclusive); "
      "must be greater than start_ticks";
    const detail::ObjectField fields[]{
      { "start_ticks", std::move (start_schema) },
      { "end_ticks",   std::move (end_schema)   },
    };
    auto schema = detail::object_schema (fields);
    schema["additionalProperties"] = false;
    return schema;
  }

  static std::expected<ContentTickRangeParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &env)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    if (!value.is_object ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            "expected an object with 'start_ticks' and 'end_ticks'" });
      }
    static constexpr std::array<std::string_view, 2> kAllowed{
      "start_ticks", "end_ticks"
    };
    if (const auto refusal = detail::reject_unknown_fields (value, kAllowed))
      {
        return std::unexpected (*refusal);
      }
    detail::ObjectReader read{ value, env };
    ContentTickRange     range;
    range.start = read.read<detail::ClipTicks> ("start_ticks");
    range.end = read.read<detail::ClipTicks> ("end_ticks");
    if (const auto refusal = read.failure ())
      {
        return std::unexpected (*refusal);
      }
    return from_value (range);
  }

  /**
   * Validates a range directly. Refuses ticks outside the bounds of the
   * tick parameter and a range where `end <= start`.
   */
  static std::expected<ContentTickRangeParam, Refusal>
  from_value (ContentTickRange range)
  {
    if (
      const auto refusal =
        detail::refusal_of (detail::ClipTicks::from_value (range.start)))
      {
        return std::unexpected (
          Refusal{
            refusal->kind,
            fmt::format ("the field 'start_ticks': {}", refusal->reason) });
      }
    if (
      const auto refusal =
        detail::refusal_of (detail::ClipTicks::from_value (range.end)))
      {
        return std::unexpected (
          Refusal{
            refusal->kind,
            fmt::format ("the field 'end_ticks': {}", refusal->reason) });
      }
    if (range.end <= range.start)
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            "end_ticks must be greater than start_ticks" });
      }
    return ContentTickRangeParam{ range };
  }

  ContentTickRange value () const { return range_; }

private:
  explicit ContentTickRangeParam (ContentTickRange range) : range_ (range) { }
  ContentTickRange range_;
};

/** Longest identifier and install location a plugin argument takes, in bytes. */
inline constexpr std::size_t kMaxPluginIdentifierBytes = 4096;

/**
 * An installed plugin as an argument names it: the identity plugin.list
 * reports, and where the copy to use is installed when the plugin is
 * installed in more than one place.
 */
struct PluginDescriptorRef
{
  plugins::PluginIdentity identity;

  /**
   * Where the copy to use is installed, as plugin.list reports it. An
   * empty location takes the first installed copy in catalog order.
   */
  utils::Utf8String path_or_id;
};

/**
 * A required parameter naming an installed plugin by the fields
 * plugin.list reports: its format and the identifier the format gives
 * it, and optionally where the copy to use is installed.
 */
class PluginDescriptorParam
{
public:
  using ValueType = PluginDescriptorRef;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    auto protocol = EnumParam<plugins::Protocol::ProtocolType>::describe ();
    protocol["description"] = "The plugin format";
    auto unique_id = StringParam<1, kMaxPluginIdentifierBytes>::describe ();
    unique_id["description"] =
      "The identifier the format gives the plugin, such as an LV2 URI "
      "or a CLAP id";
    auto path_or_id = StringParam<1, kMaxPluginIdentifierBytes>::describe ();
    path_or_id["description"] =
      "Where the copy to use is installed; the first installed copy is "
      "taken when absent";
    const detail::ObjectField fields[]{
      { "protocol", std::move (protocol) },
      { "unique_id", std::move (unique_id) },
      { "path_or_id", std::move (path_or_id), false },
    };
    auto schema = detail::object_schema (fields);
    schema["additionalProperties"] = false;
    return schema;
  }

  static std::expected<PluginDescriptorParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &env)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            .kind = utils::RefusalKind::MissingParameter,
            .reason = "this parameter is required" });
      }
    if (!value.is_object ())
      {
        return std::unexpected (
          Refusal{
            .kind = utils::RefusalKind::InvalidParameter,
            .reason = "expected an object with protocol and unique_id" });
      }
    if (
      const auto refusal = detail::reject_unknown_fields (
        value,
        std::array<std::string_view, 3>{ "protocol", "unique_id", "path_or_id" }))
      {
        return std::unexpected (*refusal);
      }
    detail::ObjectReader read{ value, env };
    const auto           protocol =
      read.read<EnumParam<plugins::Protocol::ProtocolType>> ("protocol");
    const auto unique_id =
      read.read<StringParam<1, kMaxPluginIdentifierBytes>> ("unique_id");
    const auto path_or_id = read.read<
      OptionalParam<StringParam<1, kMaxPluginIdentifierBytes>>> ("path_or_id");
    if (const auto refusal = read.failure ())
      {
        return std::unexpected (*refusal);
      }
    return from_value (
      PluginDescriptorRef{
        .identity =
          plugins::PluginIdentity{
                                  .protocol_ = protocol,
                                  .unique_id_ = unique_id,
                                  },
        .path_or_id = path_or_id.value_or (utils::Utf8String{                     }
          )
    });
  }

  /** Validates a value directly. An empty identifier is refused. */
  static std::expected<PluginDescriptorParam, Refusal>
  from_value (PluginDescriptorRef ref)
  {
    if (ref.identity.unique_id_.empty ())
      {
        return std::unexpected (
          Refusal{
            .kind = utils::RefusalKind::InvalidParameter,
            .reason = "the identifier of the plugin is empty" });
      }
    return PluginDescriptorParam{ std::move (ref) };
  }

  const PluginDescriptorRef &value () const { return ref_; }

private:
  explicit PluginDescriptorParam (PluginDescriptorRef ref)
      : ref_ (std::move (ref))
  {
  }
  PluginDescriptorRef ref_;
};

/** The most chord objects one call takes. */
inline constexpr std::size_t kMaxChordObjectsPerCall = 100000;

/** The most automation points one call takes. */
inline constexpr std::size_t kMaxAutomationPointsPerCall = 100000;

/** The most arranger objects one call takes. */
inline constexpr std::size_t kMaxArrangerObjectsPerCall = 100000;

/** The chord objects of a chord clip; at least one. */
using ChordSpecsParam = ArrayParam<ChordSpecParam, 1, kMaxChordObjectsPerCall>;

/** The automation points of an automation clip; at least one. */
using AutomationPointSpecsParam =
  ArrayParam<AutomationPointSpecParam, 1, kMaxAutomationPointsPerCall>;

/**
 * The name of the objects of @p T in the reasons of refusals, for
 * example "midi clip".
 */
template <typename T> struct ObjectLabel;
template <> struct ObjectLabel<structure::tracks::Track>
{
  static constexpr std::string_view value = "track";
};
template <> struct ObjectLabel<structure::arrangement::Clip>
{
  static constexpr std::string_view value = "clip";
};
template <> struct ObjectLabel<structure::arrangement::MidiClip>
{
  static constexpr std::string_view value = "midi clip";
};
template <> struct ObjectLabel<structure::arrangement::AudioClip>
{
  static constexpr std::string_view value = "audio clip";
};
template <> struct ObjectLabel<structure::arrangement::ChordClip>
{
  static constexpr std::string_view value = "chord clip";
};
template <> struct ObjectLabel<structure::arrangement::AutomationClip>
{
  static constexpr std::string_view value = "automation clip";
};
template <> struct ObjectLabel<structure::arrangement::ChordObject>
{
  static constexpr std::string_view value = "chord object";
};
template <> struct ObjectLabel<structure::arrangement::MidiNote>
{
  static constexpr std::string_view value = "midi note";
};
template <> struct ObjectLabel<structure::arrangement::AutomationPoint>
{
  static constexpr std::string_view value = "automation point";
};
template <> struct ObjectLabel<structure::arrangement::TempoObject>
{
  static constexpr std::string_view value = "tempo event";
};
template <> struct ObjectLabel<structure::arrangement::TimeSignatureObject>
{
  static constexpr std::string_view value = "time signature event";
};
template <> struct ObjectLabel<structure::arrangement::ScaleObject>
{
  static constexpr std::string_view value = "scale object";
};
template <> struct ObjectLabel<structure::tracks::TrackLane>
{
  static constexpr std::string_view value = "track lane";
};
template <> struct ObjectLabel<structure::tracks::AutomationTrack>
{
  static constexpr std::string_view value = "automation track";
};
template <> struct ObjectLabel<structure::scenes::ClipSlot>
{
  static constexpr std::string_view value = "clip slot";
};
template <> struct ObjectLabel<structure::arrangement::ArrangerObject>
{
  static constexpr std::string_view value = "arranger object";
};
template <> struct ObjectLabel<plugins::Plugin>
{
  static constexpr std::string_view value = "plugin";
};

/**
 * A required parameter identifying an object of @p T of the project by
 * its UUID.
 *
 * Parses the UUID and resolves it against the project registry; a
 * value that is not a UUID, or a UUID that names no registered object of
 * that type, is refused.
 */
template <typename T> class RegistryObjectParam
{
public:
  using ValueType = T *;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    return {
      { "type",   "string" },
      { "format", "uuid"   },
    };
  }

  static std::expected<RegistryObjectParam, Refusal>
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
            fmt::format (
              "expected the {} UUID as a string", ObjectLabel<T>::value) });
      }
    const auto str = value.get<std::string> ();
    auto       object = resolve_registry_object<T> (
      env.project_object_registry (), str, ObjectLabel<T>::value);
    if (!object.has_value ())
      {
        return std::unexpected (object.error ());
      }
    return RegistryObjectParam{ object.value (), str };
  }

  /**
   * Takes a live object; the UUID string reported in results is
   * derived from the object itself.
   */
  static std::expected<RegistryObjectParam, Refusal> from_value (T * object)
  {
    if (object == nullptr)
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter,
            fmt::format ("the {} is required", ObjectLabel<T>::value) });
      }
    return RegistryObjectParam{
      object, uuid_to_string (type_safe::get (object->get_uuid ()))
    };
  }

  T * value () const { return object_; }

  /** The UUID string identifying the object in reports. */
  const std::string &uuid_string () const { return uuid_; }

private:
  explicit RegistryObjectParam (T * object, std::string uuid)
      : object_ (object), uuid_ (std::move (uuid))
  {
  }
  T *         object_;
  std::string uuid_;
};

/** A clip of any kind, as a pointer to the base class Clip. */
using AnyClipParam = RegistryObjectParam<structure::arrangement::Clip>;
using MidiClipParam = RegistryObjectParam<structure::arrangement::MidiClip>;
using AudioClipParam = RegistryObjectParam<structure::arrangement::AudioClip>;
using ChordClipParam = RegistryObjectParam<structure::arrangement::ChordClip>;
using AutomationClipParam =
  RegistryObjectParam<structure::arrangement::AutomationClip>;
using ChordObjectParam =
  RegistryObjectParam<structure::arrangement::ChordObject>;
using MidiNoteParam = RegistryObjectParam<structure::arrangement::MidiNote>;
using AutomationPointParam =
  RegistryObjectParam<structure::arrangement::AutomationPoint>;
using TempoObjectParam =
  RegistryObjectParam<structure::arrangement::TempoObject>;
using TimeSignatureObjectParam =
  RegistryObjectParam<structure::arrangement::TimeSignatureObject>;
using ScaleObjectParam =
  RegistryObjectParam<structure::arrangement::ScaleObject>;
using TrackLaneParam = RegistryObjectParam<structure::tracks::TrackLane>;
using AutomationTrackParam =
  RegistryObjectParam<structure::tracks::AutomationTrack>;
using ClipSlotParam = RegistryObjectParam<structure::scenes::ClipSlot>;
using ArrangerObjectParam =
  RegistryObjectParam<structure::arrangement::ArrangerObject>;

/** The automation points one call takes; at least one. */
using AutomationPointsParam =
  ArrayParam<AutomationPointParam, 1, kMaxAutomationPointsPerCall>;

/** The arranger objects one call takes; at least one. */
using ArrangerObjectsParam =
  ArrayParam<ArrangerObjectParam, 1, kMaxArrangerObjectsPerCall>;

/** The clips of any kind one call takes; at least one. */
using ClipsParam = ArrayParam<AnyClipParam, 1, kMaxArrangerObjectsPerCall>;

/** The audio clips one call takes; at least one. */
using AudioClipsParam =
  ArrayParam<AudioClipParam, 1, kMaxArrangerObjectsPerCall>;

/** A plugin of the project, as a pointer to the plugin. */
using PluginParam = RegistryObjectParam<plugins::Plugin>;

/** The most plugins one call takes. */
inline constexpr std::size_t kMaxPluginsPerCall = 1000;

/** The plugins one call takes; at least one. */
using PluginsParam = ArrayParam<PluginParam, 1, kMaxPluginsPerCall>;

/** The most tracks one call takes. */
inline constexpr std::size_t kMaxTracksPerCall = 1000;

/** The tracks one call takes; at least one. */
using TracksParam = ArrayParam<TrackParam, 1, kMaxTracksPerCall>;

/** The types of plugin groups, in the order their names are listed. */
inline constexpr auto kPluginGroupTypes = std::array{
  plugins::PluginGroup::DeviceGroupType::Instrument,
  plugins::PluginGroup::DeviceGroupType::MIDI,
  plugins::PluginGroup::DeviceGroupType::Audio,
  plugins::PluginGroup::DeviceGroupType::CV,
};

/**
 * The name of the plugin group type @p type in the arguments and the
 * results of operations, for example "inserts".
 */
[[nodiscard]] constexpr std::string_view
to_string (plugins::PluginGroup::DeviceGroupType type)
{
  using Type = plugins::PluginGroup::DeviceGroupType;
  switch (type)
    {
    case Type::Instrument:
      return "instrument";
    case Type::MIDI:
      return "midi_fx";
    case Type::Audio:
      return "inserts";
    case Type::CV:
      return "modulators";
    }
  std::unreachable ();
}

/**
 * The plugin group type with the name @p name, or no value when no
 * type has that name.
 */
[[nodiscard]] constexpr std::optional<plugins::PluginGroup::DeviceGroupType>
plugin_group_type_from_string (std::string_view name)
{
  for (const auto type : kPluginGroupTypes)
    {
      if (to_string (type) == name)
        {
          return type;
        }
    }
  return std::nullopt;
}

/**
 * A required parameter naming a type of plugin group by its name in
 * the arguments and the results of operations: "instrument", "midi_fx",
 * "inserts" or "modulators".
 */
class PluginGroupParam
{
public:
  using ValueType = plugins::PluginGroup::DeviceGroupType;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    auto names = nlohmann::json::array ();
    for (const auto type : kPluginGroupTypes)
      {
        names.push_back (std::string (to_string (type)));
      }
    return {
      { "type", "string"          },
      { "enum", std::move (names) },
    };
  }

  static std::expected<PluginGroupParam, Refusal>
  parse (const nlohmann::json &value, const OperationEnvironment &)
  {
    if (value.is_null ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::MissingParameter, "this parameter is required" });
      }
    std::string allowed_names;
    for (const auto type : kPluginGroupTypes)
      {
        if (!allowed_names.empty ())
          {
            allowed_names += ", ";
          }
        allowed_names += to_string (type);
      }
    if (!value.is_string ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            fmt::format (
              "expected a plugin group (one of: {}), got {}", allowed_names,
              value.dump ()) });
      }
    const auto type = plugin_group_type_from_string (value.get<std::string> ());
    if (!type.has_value ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            fmt::format (
              "'{}' is not one of: {}", value.get<std::string> (),
              allowed_names) });
      }
    return PluginGroupParam{ *type };
  }

  /** Rejects values that are not one of the four types. */
  static std::expected<PluginGroupParam, Refusal> from_value (ValueType type)
  {
    if (magic_enum::enum_contains (type))
      {
        return PluginGroupParam{ type };
      }
    return std::unexpected (
      Refusal{
        utils::RefusalKind::InvalidParameter,
        "not one of this enumeration's values" });
  }

  ValueType value () const { return type_; }

private:
  explicit PluginGroupParam (ValueType type) : type_ (type) { }
  ValueType type_;
};

namespace detail
{
/** Whether @p Types holds no type twice. */
template <typename... Types> inline constexpr bool are_distinct_v = true;
template <typename Type, typename... Rest>
inline constexpr bool are_distinct_v<Type, Rest...> =
  (!std::is_same_v<Type, Rest> && ...) && are_distinct_v<Rest...>;
} // namespace detail

/**
 * A required parameter naming an object of one of the kinds @p Kinds,
 * each a parameter type whose value is a pointer to its object.
 *
 * The schema has one anyOf branch per kind. A value is the UUID of an
 * object of one of the kinds; a UUID that names no such object is
 * refused. Each kind is checked when the value is parsed.
 */
template <ParamType... Kinds> class VariantParam
{
  static_assert (
    (std::is_pointer_v<typename Kinds::ValueType> && ...),
    "the value of every kind is a pointer to its object");
  static_assert (sizeof...(Kinds) > 0, "a variant takes at least one kind");
  static_assert (
    detail::are_distinct_v<typename Kinds::ValueType...>,
    "every kind takes a distinct value type");

public:
  using ValueType = std::variant<typename Kinds::ValueType...>;

  static constexpr bool is_required () { return true; }

  static nlohmann::json describe ()
  {
    auto branches = nlohmann::json::array ();
    (branches.push_back (describe_branch<Kinds> ()), ...);
    return {
      { "anyOf", std::move (branches) }
    };
  }

  static std::expected<VariantParam, Refusal>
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
            fmt::format (
              "expected the UUID of {} as a string", kinds_label (true)) });
      }
    // A value that is not a UUID is refused by every kind before any
    // lookup; that refusal names the cause
    std::optional<Refusal>   cause;
    std::optional<ValueType> object;
    (([&]<typename Kind> {
       if (object.has_value ())
         {
           return;
         }
       auto parsed = Kind::parse (value, env);
       if (parsed.has_value ())
         {
           object.emplace (parsed->value ());
         }
       else if (
         parsed.error ().kind != utils::RefusalKind::NotFound
         && !cause.has_value ())
         {
           cause = parsed.error ();
         }
     }).template operator()<Kinds> (),
     ...);
    if (!object.has_value ())
      {
        return std::unexpected (
          cause.has_value ()
            ? *cause
            : Refusal{
                utils::RefusalKind::NotFound,
                fmt::format (
                  "no {} with UUID {}", kinds_label (false),
                  value.get<std::string> ()) });
      }
    return VariantParam{ std::move (*object) };
  }

  /**
   * Takes a live object as a pointer to its kind; a null pointer is
   * refused by the kind it belongs to.
   */
  static std::expected<VariantParam, Refusal> from_value (ValueType value)
  {
    const auto refusal = std::visit (
      [&] (auto * pointer) -> std::optional<Refusal> {
        std::optional<Refusal> failure;
        (([&]<typename Kind> {
           if constexpr (
             std::same_as<decltype (pointer), typename Kind::ValueType>)
             {
               auto checked = Kind::from_value (pointer);
               if (!checked.has_value ())
                 {
                   failure = checked.error ();
                 }
             }
         }).template operator()<Kinds> (),
         ...);
        return failure;
      },
      value);
    if (refusal.has_value ())
      {
        return std::unexpected (*refusal);
      }
    return VariantParam{ std::move (value) };
  }

  /** The object, as a pointer to the kind it is of. */
  const ValueType &value () const { return value_; }

private:
  template <typename Kind>
  using KindObject = std::remove_pointer_t<typename Kind::ValueType>;

  template <typename Kind> static constexpr std::string_view kind_label ()
  {
    return ObjectLabel<KindObject<Kind>>::value;
  }

  /** The schema of @p Kind as a branch, described by its kind. */
  template <typename Kind> static nlohmann::json describe_branch ()
  {
    const auto label = kind_label<Kind> ();
    auto       branch = Kind::describe ();
    branch["description"] = fmt::format ("{} {}", article_of (label), label);
    return branch;
  }

  /** The indefinite article before @p label: "an" before a vowel. */
  static std::string_view article_of (std::string_view label)
  {
    if (!label.empty () && std::string_view ("aeiou").contains (label.front ()))
      {
        return "an";
      }
    return "a";
  }

  /**
   * The kinds joined for a sentence: with articles "a track, a track
   * lane or a clip slot", without them "track, track lane or clip
   * slot".
   */
  static std::string kinds_label (bool with_articles)
  {
    const auto names =
      std::array{ kind_label<Kinds> ()... }
      | std::views::transform ([&] (std::string_view label) {
          return with_articles
                   ? fmt::format ("{} {}", article_of (label), label)
                   : std::string (label);
        })
      | std::ranges::to<std::vector> ();
    return fmt::format (
      "{}{}{}", fmt::join (names | std::views::take (names.size () - 1), ", "),
      names.size () > 1 ? " or " : "", names.back ());
  }

  explicit VariantParam (ValueType value) : value_ (std::move (value)) { }
  ValueType value_;
};

/**
 * The owner of a new MIDI or audio clip: the track, which receives it
 * in a lane, a lane of the track, or a clip slot.
 */
using ClipOwnerParam = VariantParam<TrackParam, TrackLaneParam, ClipSlotParam>;

/** A clip of any kind: a MIDI clip, an audio clip, a chord clip or an
 * automation clip. */
using ClipParam =
  VariantParam<MidiClipParam, AudioClipParam, ChordClipParam, AutomationClipParam>;

/**
 * A clip whose contents can be split: a MIDI clip or a chord clip.
 */
using SplittableClipParam = VariantParam<MidiClipParam, ChordClipParam>;

/**
 * A clip whose contents can receive pasted objects: a MIDI clip, an
 * automation clip or a chord clip.
 */
using PasteableClipParam =
  VariantParam<MidiClipParam, AutomationClipParam, ChordClipParam>;

} // namespace zrythm::operations
