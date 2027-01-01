// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <cmath>
#include <expected>
#include <filesystem>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <system_error>
#include <utility>
#include <vector>

#include "utils/app_settings.h"
#include "utils/utf8_string.h"

#include <QFile>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QKeySequence>
#include <QMetaEnum>
#include <QMetaObject>
#include <QMetaProperty>
#include <QMetaType>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QtCore/Qt>
#include <QtGlobal>
#include <QtTypes>

#include "helpers/visual_capture.h"

#include "capture/figure_definition.h"

namespace zrythm::capture
{

using namespace Qt::StringLiterals;

namespace
{

/** @brief The keys of a figure definition. */
constexpr std::array kDefinitionKeys{
  "title",   "manual", "window", "settings",  "script",     "steps", "settle",
  "pointer", "grab",   "band",   "tolerance", "properties", "zoom",  "callouts",
};

/** @brief The name of a kind of notification, with the kind. */
using NotificationKindName = std::pair<const char *, NotificationKind>;

/** @brief The kinds of notification. */
constexpr std::array kNotificationKinds{
  NotificationKindName{ "info",    NotificationKind::Info    },
  NotificationKindName{ "success", NotificationKind::Success },
  NotificationKindName{ "warning", NotificationKind::Warning },
  NotificationKindName{ "error",   NotificationKind::Error   },
};

/** @brief The key of a pointer action in a step, with the kind of the
 * action. */
using PointerAction = std::pair<const char *, Step::Kind>;

/** @brief The pointer actions of a step. */
constexpr std::array kPointerActions{
  PointerAction{ "click",       Step::Kind::Click       },
  PointerAction{ "doubleClick", Step::Kind::DoubleClick },
  PointerAction{ "rightClick",  Step::Kind::RightClick  },
  PointerAction{ "press",       Step::Kind::Press       },
  PointerAction{ "move",        Step::Kind::Move        },
  PointerAction{ "release",     Step::Kind::Release     },
};

/** @brief Returns the path as text. */
QString
describe_path (const std::filesystem::path &path)
{
  return utils::Utf8String::from_path (path).to_qstring ();
}

/** @brief Returns the text of an error of the file system. */
QString
describe_error (const std::error_code &error)
{
  return utils::Utf8String::from_utf8_encoded_string (error.message ())
    .to_qstring ();
}

/** @brief Returns the rectangle of a window of @p size at the origin. */
QRect
make_window_rect (const QSize &size)
{
  return QRect{ QPoint{}, size };
}

/**
 * @brief Returns the rectangle that an image holds in window coordinates:
 * @p grab, or the whole window of @p window_size when there is none, and
 * the band of @p band pixels below it.
 */
QRect
make_image_rect (
  const std::optional<QRect> &grab,
  const QSize                &window_size,
  int                         band)
{
  const QRect held = grab ? *grab : make_window_rect (window_size);
  return QRect{
    held.topLeft (), QSize{ held.width (), held.height () + band }
  };
}

/** @brief Returns the text of a size, for a message. */
QString
describe_size (const QSize &size)
{
  return u"%1x%2"_s.arg (size.width ()).arg (size.height ());
}

std::expected<QString, QString>
read_string (const QJsonValue &value, const QString &what)
{
  if (!value.isString ())
    return std::unexpected (u"%1 must be a string."_s.arg (what));
  return value.toString ();
}

/** @brief Reads a string that must not be empty. */
std::expected<QString, QString>
read_non_empty_string (const QJsonValue &value, const QString &what)
{
  auto text = read_string (value, what);
  if (!text)
    return text;
  if (text->isEmpty ())
    return std::unexpected (u"%1 must not be empty."_s.arg (what));
  return text;
}

/**
 * @brief Returns the object of @p value.
 *
 * @param value The value.
 * @param what The name of the value for a message.
 * @param keys The keys that the object may hold.
 * @return The object, or the reason when the value is no object or holds a
 * key that @p keys does not name.
 */
std::expected<QJsonObject, QString>
read_object (
  const QJsonValue        &value,
  const QString           &what,
  std::span<const QString> keys)
{
  if (!value.isObject ())
    return std::unexpected (u"%1 must be an object."_s.arg (what));
  const auto object = value.toObject ();
  for (auto it = object.constBegin (); it != object.constEnd (); ++it)
    {
      if (std::ranges::find (keys, it.key ()) == keys.end ())
        {
          return std::unexpected (
            u"%1 has the unknown key \"%2\"."_s.arg (what, it.key ()));
        }
    }
  return object;
}

/**
 * @brief Reads a whole number.
 *
 * @param value The value.
 * @param what The name of the value for a message.
 * @param minimum The smallest number that is accepted.
 * @param maximum The largest number that is accepted.
 * @return The number, or the reason when the value is not a whole number
 * in the range.
 */
std::expected<int, QString>
read_integer (
  const QJsonValue &value,
  const QString    &what,
  int               minimum,
  int               maximum)
{
  if (!value.isDouble ())
    return std::unexpected (u"%1 must be a whole number."_s.arg (what));
  const double number = value.toDouble ();
  if (number != std::floor (number) || number < minimum || number > maximum)
    {
      return std::unexpected (u"%1 must be a whole number from %2 to %3."_s.arg (
        what, QString::number (minimum), QString::number (maximum)));
    }
  return static_cast<int> (number);
}

std::expected<QPoint, QString>
read_point (const QJsonValue &value, const QString &what)
{
  if (!value.isArray ())
    return std::unexpected (u"%1 must be [x, y]."_s.arg (what));
  const auto array = value.toArray ();
  if (array.size () != 2)
    return std::unexpected (u"%1 must hold two numbers."_s.arg (what));
  const auto x =
    read_integer (array.first (), what, 0, std::numeric_limits<int>::max ());
  if (!x)
    return std::unexpected (x.error ());
  const auto y =
    read_integer (array.last (), what, 0, std::numeric_limits<int>::max ());
  if (!y)
    return std::unexpected (y.error ());
  return QPoint{ *x, *y };
}

/** @brief Reads a point that must lie inside @p rect, the @p area of a
 * message. */
std::expected<QPoint, QString>
read_contained_point (
  const QJsonValue &value,
  const QString    &what,
  const QRect      &rect,
  const QString    &area)
{
  auto point = read_point (value, what);
  if (!point)
    return point;
  if (!rect.contains (*point))
    {
      return std::unexpected (u"%1 must lie inside the %2 of %3 pixels."_s.arg (
        what, area, describe_size (rect.size ())));
    }
  return point;
}

/** @brief Reads a point that must lie inside a window of @p window_size. */
std::expected<QPoint, QString>
read_window_point (
  const QJsonValue &value,
  const QString    &what,
  const QSize      &window_size)
{
  return read_contained_point (
    value, what, make_window_rect (window_size), u"window"_s);
}

/** @brief Reads a point that must lie inside @p image_rect. */
std::expected<QPoint, QString>
read_image_point (
  const QJsonValue &value,
  const QString    &what,
  const QRect      &image_rect)
{
  return read_contained_point (value, what, image_rect, u"image"_s);
}

/**
 * @brief Reads the position of a pointer action, which must lie inside a
 * window of @p window_size and must not be the origin.
 *
 * QTest takes the origin as "no position" and uses the center of the window
 * instead, so a pointer action cannot name it.
 */
std::expected<QPoint, QString>
read_action_point (
  const QJsonValue &value,
  const QString    &what,
  const QSize      &window_size)
{
  auto point = read_window_point (value, what, window_size);
  if (!point)
    return point;
  if (point->isNull ())
    {
      return std::unexpected (
        u"%1 must not be [0, 0]: QTest takes the origin as no position and "
        "uses the center of the window instead."_s.arg (what));
    }
  return point;
}

std::expected<QSize, QString>
read_window_size (const QJsonValue &value, const QString &what)
{
  static const std::array kKeys{ u"width"_s, u"height"_s };
  const auto              object = read_object (value, what, kKeys);
  if (!object)
    return std::unexpected (object.error ());
  const auto width = read_integer (
    object->value (u"width"_s), u"%1: width"_s.arg (what), 1,
    std::numeric_limits<int>::max ());
  if (!width)
    return std::unexpected (width.error ());
  const auto height = read_integer (
    object->value (u"height"_s), u"%1: height"_s.arg (what), 1,
    std::numeric_limits<int>::max ());
  if (!height)
    return std::unexpected (height.error ());
  const QSize size{ *width, *height };
  if (static_cast<qint64> (size.width ()) * size.height () > kMaxWindowPixels)
    {
      return std::unexpected (u"%1 may have at most %2 pixels."_s.arg (
        what, QString::number (kMaxWindowPixels)));
    }
  return size;
}

std::expected<QRect, QString>
read_grab (const QJsonValue &value, const QString &what, const QSize &window_size)
{
  static const std::array kKeys{ u"x"_s, u"y"_s, u"width"_s, u"height"_s };
  const auto              object = read_object (value, what, kKeys);
  if (!object)
    return std::unexpected (object.error ());
  // Each part is at most as large as the window
  const auto read_part = [&] (const QString &part, int minimum, int maximum) {
    return read_integer (
      object->value (part), u"%1: %2"_s.arg (what, part), minimum, maximum);
  };
  const auto x = read_part (u"x"_s, 0, window_size.width () - 1);
  if (!x)
    return std::unexpected (x.error ());
  const auto y = read_part (u"y"_s, 0, window_size.height () - 1);
  if (!y)
    return std::unexpected (y.error ());
  const auto width = read_part (u"width"_s, 1, window_size.width ());
  if (!width)
    return std::unexpected (width.error ());
  const auto height = read_part (u"height"_s, 1, window_size.height ());
  if (!height)
    return std::unexpected (height.error ());
  const QRect rect{
    QPoint{ *x,     *y      },
    QSize{ *width, *height }
  };
  if (!make_window_rect (window_size).contains (rect))
    {
      return std::unexpected (
        u"%1 must lie inside the window of %2 pixels."_s.arg (
          what, describe_size (window_size)));
    }
  return rect;
}

std::expected<QKeySequence, QString>
read_key_sequence (const QJsonValue &value, const QString &what)
{
  const auto text = read_string (value, what);
  if (!text)
    return std::unexpected (text.error ());
  const QKeySequence sequence{ *text, QKeySequence::PortableText };
  if (sequence.isEmpty () || sequence[0].key () == Qt::Key_unknown)
    return std::unexpected (u"%1 is not a key sequence."_s.arg (what));
  return sequence;
}

/**
 * @brief Reads the message of a notify step.
 *
 * @param value The value.
 * @param what The name of the value for a message.
 * @return The message, or the reason when the value is no object, holds an
 * unknown key, lacks the severity or the title, or holds a value of the
 * wrong type or outside its range.
 */
std::expected<NotificationMessage, QString>
read_notification (const QJsonValue &value, const QString &what)
{
  static const std::array kKeys{
    u"severity"_s, u"title"_s, u"detail"_s, u"tag"_s, u"count"_s
  };
  const auto object = read_object (value, what, kKeys);
  if (!object)
    return std::unexpected (object.error ());

  const auto severity =
    read_string (object->value (u"severity"_s), u"%1: severity"_s.arg (what));
  if (!severity)
    return std::unexpected (severity.error ());
  const auto kind = std::ranges::find (
    kNotificationKinds, *severity, &NotificationKindName::first);
  if (kind == kNotificationKinds.end ())
    {
      return std::unexpected (
        u"%1: severity must be one of: info, success, warning, error."_s.arg (
          what));
    }

  const auto title = read_non_empty_string (
    object->value (u"title"_s), u"%1: title"_s.arg (what));
  if (!title)
    return std::unexpected (title.error ());

  NotificationMessage message{
    .kind = kind->second, .title = *title, .detail = {}, .tag = {}
  };
  if (object->contains (u"detail"_s))
    {
      const auto detail =
        read_string (object->value (u"detail"_s), u"%1: detail"_s.arg (what));
      if (!detail)
        return std::unexpected (detail.error ());
      message.detail = *detail;
    }
  if (object->contains (u"tag"_s))
    {
      const auto tag =
        read_string (object->value (u"tag"_s), u"%1: tag"_s.arg (what));
      if (!tag)
        return std::unexpected (tag.error ());
      message.tag = *tag;
    }
  if (object->contains (u"count"_s))
    {
      const auto count = read_integer (
        object->value (u"count"_s), u"%1: count"_s.arg (what), 1,
        kMaxNotificationCount);
      if (!count)
        return std::unexpected (count.error ());
      message.count = *count;
    }
  return message;
}

/**
 * @brief Reads the property that a waitFor step waits for.
 *
 * @param value The value.
 * @param what The name of the value for a message.
 * @return The property, or the reason when the value is no object, holds an
 * unknown key, lacks a key, or holds a value of the wrong type.
 */
std::expected<ItemPropertyTarget, QString>
read_target (const QJsonValue &value, const QString &what)
{
  static const std::array kKeys{ u"item"_s, u"property"_s, u"atLeast"_s };
  const auto              object = read_object (value, what, kKeys);
  if (!object)
    return std::unexpected (object.error ());
  const auto item =
    read_non_empty_string (object->value (u"item"_s), u"%1: item"_s.arg (what));
  if (!item)
    return std::unexpected (item.error ());
  const auto property = read_non_empty_string (
    object->value (u"property"_s), u"%1: property"_s.arg (what));
  if (!property)
    return std::unexpected (property.error ());
  const auto at_least = object->value (u"atLeast"_s);
  if (!at_least.isDouble ())
    return std::unexpected (u"%1: atLeast must be a number."_s.arg (what));
  return ItemPropertyTarget{
    .object_name = *item, .name = *property, .at_least = at_least.toDouble ()
  };
}

/**
 * @brief Reads the start and the end position of @p action, which holds
 * [x, y] for each. Both positions must lie inside a window of @p
 * window_size.
 *
 * @param action The value of the key of the step.
 * @param action_text The step and its key, for a message.
 * @param window_size Size of the project window.
 * @return The start and the end position, or the reason when the value
 * does not hold two positions or a position is invalid.
 */
std::expected<std::pair<QPoint, QPoint>, QString>
read_drag_positions (
  const QJsonValue &action,
  const QString    &action_text,
  const QSize      &window_size)
{
  const auto positions = action.toArray ();
  if (!action.isArray () || positions.size () != 2)
    {
      return std::unexpected (
        u"%1 must hold [x, y] for the start and [x, y] for the end."_s.arg (
          action_text));
    }
  const auto start = read_action_point (
    positions.first (), u"%1: start"_s.arg (action_text), window_size);
  if (!start)
    return std::unexpected (start.error ());
  const auto end = read_action_point (
    positions.last (), u"%1: end"_s.arg (action_text), window_size);
  if (!end)
    return std::unexpected (end.error ());
  return std::pair{ *start, *end };
}

std::expected<Step, QString>
read_step (const QJsonValue &value, const QString &what, const QSize &window_size)
{
  if (!value.isObject ())
    {
      return std::unexpected (
        u"%1 must be an object with one action."_s.arg (what));
    }
  const auto object = value.toObject ();
  if (object.size () != 1)
    {
      return std::unexpected (u"%1 must hold exactly one action."_s.arg (what));
    }
  const auto    key = object.keys ().front ();
  const auto    action = object.value (key);
  const QString action_text = u"%1 (%2)"_s.arg (what, key);

  Step step{
    .kind = Step::Kind::Wait,
    .notification = std::nullopt,
    .target = std::nullopt,
  };
  const auto pointer_action =
    std::ranges::find (kPointerActions, key, &PointerAction::first);
  if (pointer_action != kPointerActions.end ())
    {
      const auto point = read_action_point (action, action_text, window_size);
      if (!point)
        return std::unexpected (point.error ());
      step.kind = pointer_action->second;
      step.position = *point;
      return step;
    }
  if (key == u"drag"_s || key == u"holdDrag"_s)
    {
      const auto positions =
        read_drag_positions (action, action_text, window_size);
      if (!positions)
        return std::unexpected (positions.error ());
      step.kind = key == u"drag"_s ? Step::Kind::Drag : Step::Kind::HoldDrag;
      step.position = positions->first;
      step.end_position = positions->second;
      return step;
    }
  if (key == u"key"_s)
    {
      const auto sequence = read_key_sequence (action, action_text);
      if (!sequence)
        return std::unexpected (sequence.error ());
      step.kind = Step::Kind::Key;
      step.key_sequence = *sequence;
      return step;
    }
  if (key == u"wait"_s)
    {
      const auto milliseconds = read_integer (
        action, action_text, 0, static_cast<int> (kMaxWaitTime.count ()));
      if (!milliseconds)
        return std::unexpected (milliseconds.error ());
      step.wait_time = std::chrono::milliseconds{ *milliseconds };
      return step;
    }
  if (key == u"notify"_s)
    {
      auto message = read_notification (action, action_text);
      if (!message)
        return std::unexpected (message.error ());
      step.kind = Step::Kind::Notify;
      step.notification = std::move (*message);
      return step;
    }
  if (key == u"waitFor"_s)
    {
      auto target = read_target (action, action_text);
      if (!target)
        return std::unexpected (target.error ());
      step.kind = Step::Kind::WaitFor;
      step.target = std::move (*target);
      return step;
    }
  return std::unexpected (
    u"%1 has the unknown action \"%2\"."_s.arg (what, key));
}

std::expected<std::vector<Step>, QString>
read_steps (const QJsonValue &value, const QString &what, const QSize &window_size)
{
  if (!value.isArray ())
    return std::unexpected (u"%1 must be an array."_s.arg (what));
  std::vector<Step> steps;
  const auto        elements = value.toArray ();
  for (const auto index : std::views::iota (qsizetype{ 0 }, elements.size ()))
    {
      auto step = read_step (
        elements[index], u"%1[%2]"_s.arg (what, QString::number (index)),
        window_size);
      if (!step)
        return std::unexpected (step.error ());
      if (step->kind == Step::Kind::HoldDrag && index + 1 != elements.size ())
        {
          return std::unexpected (
            u"%1[%2] (holdDrag) takes the image of the figure, so it must be the "
            "last step."_s.arg (what, QString::number (index)));
        }
      steps.push_back (std::move (*step));
    }
  return steps;
}

/**
 * @brief Reads the numbers that the image draws, each at a position that
 * @p image_rect holds. Every number is used once.
 *
 * @param value The value.
 * @param what The name of the value for a message.
 * @param image_rect The part of the window that the image holds.
 * @return The numbers with their positions, or the reason when the value
 * is no array, an element is no object with a number and a position, a
 * number lies outside its range or is used twice, or a position lies
 * outside the image.
 */
std::expected<std::vector<Callout>, QString>
read_callouts (
  const QJsonValue &value,
  const QString    &what,
  const QRect      &image_rect)
{
  if (!value.isArray ())
    return std::unexpected (u"%1 must be an array."_s.arg (what));
  static const std::array kKeys{ u"number"_s, u"at"_s };
  std::vector<Callout>    callouts;
  for (const auto &element : value.toArray ())
    {
      const QString element_what =
        u"%1[%2]"_s.arg (what, QString::number (callouts.size ()));
      const auto object = read_object (element, element_what, kKeys);
      if (!object)
        return std::unexpected (object.error ());
      const auto number = read_integer (
        object->value (u"number"_s), u"%1: number"_s.arg (element_what), 1,
        kMaxCalloutNumber);
      if (!number)
        return std::unexpected (number.error ());
      const auto position = read_image_point (
        object->value (u"at"_s), u"%1: at"_s.arg (element_what), image_rect);
      if (!position)
        return std::unexpected (position.error ());
      const auto used =
        std::ranges::any_of (callouts, [&number] (const Callout &callout) {
          return callout.number == *number;
        });
      if (used)
        {
          return std::unexpected (u"%1: the number %2 is used twice."_s.arg (
            element_what, QString::number (*number)));
        }
      callouts.push_back (Callout{ .number = *number, .position = *position });
    }
  return callouts;
}

/**
 * @brief Reads the value of a setting in the type of its property.
 *
 * @param property The property of AppSettings.
 * @param value The value in the definition.
 * @param what The name of the setting for a message.
 * @return The value, or the reason when the value has the wrong type or
 * is not a name of the enum of the property.
 */
std::expected<QVariant, QString>
read_setting_value (
  const QMetaProperty &property,
  const QJsonValue    &value,
  const QString       &what)
{
  if (property.isEnumType ())
    {
      if (!value.isString ())
        {
          return std::unexpected (u"%1 must be a name of %2."_s.arg (
            what, QString::fromLatin1 (property.typeName ())));
        }
      const QMetaEnum enumerator = property.enumerator ();
      const auto      name = value.toString ().toUtf8 ();
      bool            known{};
      const int enum_value = enumerator.keyToValue (name.constData (), &known);
      if (!known)
        {
          QStringList names;
          for (const auto index : std::views::iota (0, enumerator.keyCount ()))
            {
              names.append (QString::fromLatin1 (enumerator.key (index)));
            }
          return std::unexpected (u"%1 is \"%2\" and must be one of: %3."_s.arg (
            what, value.toString (), names.join (u", "_s)));
        }
      return QVariant::fromMetaType (property.metaType (), &enum_value);
    }
  switch (property.typeId ())
    {
    case QMetaType::Bool:
      if (!value.isBool ())
        return std::unexpected (u"%1 must be true or false."_s.arg (what));
      return value.toBool ();
    case QMetaType::Int:
      {
        const auto number = read_integer (
          value, what, std::numeric_limits<int>::min (),
          std::numeric_limits<int>::max ());
        if (!number)
          return std::unexpected (number.error ());
        return *number;
      }
    case QMetaType::Double:
      if (!value.isDouble ())
        return std::unexpected (u"%1 must be a number."_s.arg (what));
      return value.toDouble ();
    case QMetaType::Float:
      {
        if (!value.isDouble ())
          return std::unexpected (u"%1 must be a number."_s.arg (what));
        const double number = value.toDouble ();
        if (
          number < -std::numeric_limits<float>::max ()
          || number > std::numeric_limits<float>::max ())
          {
            return std::unexpected (
              u"%1 must be a number that a float holds."_s.arg (what));
          }
        return static_cast<float> (number);
      }
    case QMetaType::QString:
      {
        const auto text = read_string (value, what);
        if (!text)
          return std::unexpected (text.error ());
        return *text;
      }
    case QMetaType::QStringList:
      {
        if (!value.isArray ())
          {
            return std::unexpected (
              u"%1 must be an array of strings."_s.arg (what));
          }
        QStringList list;
        for (const auto &element : value.toArray ())
          {
            if (!element.isString ())
              {
                return std::unexpected (
                  u"%1 must be an array of strings."_s.arg (what));
              }
            list.append (element.toString ());
          }
        return list;
      }
    default:
      return std::unexpected (
        u"%1 has the type %2, and a figure definition cannot set that type."_s
          .arg (what, QString::fromLatin1 (property.typeName ())));
    }
}

/**
 * @brief Returns the property named @p name that @p meta declares itself
 * and that holds a setting.
 *
 * The properties that the base classes declare, for example objectName,
 * are no settings.
 *
 * @param meta The meta object of AppSettings.
 * @param name The name of the property.
 * @return The property, or the reason when there is no such property or it
 * is not writable.
 */
std::expected<QMetaProperty, QString>
find_setting_property (const QMetaObject &meta, const QString &name)
{
  const auto text = name.toUtf8 ();
  const auto index = meta.indexOfProperty (text.constData ());
  if (index < 0 || index < meta.propertyOffset ())
    {
      return std::unexpected (
        u"\"%1\" is not a setting of the application."_s.arg (name));
    }
  const auto property = meta.property (index);
  if (!property.isWritable ())
    {
      return std::unexpected (
        u"\"%1\" is a setting that cannot be written."_s.arg (name));
    }
  return property;
}

std::expected<std::vector<SettingValue>, QString>
read_settings (const QJsonValue &value, const QString &what)
{
  if (!value.isObject ())
    return std::unexpected (u"%1 must be an object."_s.arg (what));
  const auto               &meta = utils::AppSettings::staticMetaObject;
  const auto                object = value.toObject ();
  std::vector<SettingValue> settings;
  for (auto it = object.constBegin (); it != object.constEnd (); ++it)
    {
      const auto property = find_setting_property (meta, it.key ());
      if (!property)
        {
          return std::unexpected (u"%1: %2"_s.arg (what, property.error ()));
        }
      const auto setting_value = read_setting_value (
        *property, it.value (), u"%1: %2"_s.arg (what, it.key ()));
      if (!setting_value)
        return std::unexpected (setting_value.error ());
      settings.push_back (
        SettingValue{ .name = it.key (), .value = *setting_value });
    }
  return settings;
}

std::expected<test_helpers::GoldenTolerance, QString>
read_tolerance (const QJsonValue &value, const QString &what)
{
  static const std::array kKeys{ u"channel"_s, u"share"_s };
  const auto              object = read_object (value, what, kKeys);
  if (!object)
    return std::unexpected (object.error ());
  auto tolerance = FigureDefinition{}.tolerance;
  if (object->contains (u"channel"_s))
    {
      const auto channel = read_integer (
        object->value (u"channel"_s), u"%1: channel"_s.arg (what), 0, 255);
      if (!channel)
        return std::unexpected (channel.error ());
      tolerance.channel = *channel;
    }
  if (object->contains (u"share"_s))
    {
      const auto share = object->value (u"share"_s);
      if (
        !share.isDouble () || share.toDouble () < 0.0 || share.toDouble () > 1.0)
        {
          return std::unexpected (
            u"%1: share must be a number from 0 to 1."_s.arg (what));
        }
      tolerance.max_differing_share = share.toDouble ();
    }
  return tolerance;
}

std::expected<std::vector<ItemProperty>, QString>
read_properties (const QJsonValue &value, const QString &what)
{
  if (!value.isObject ())
    return std::unexpected (u"%1 must be an object."_s.arg (what));
  const auto                object = value.toObject ();
  std::vector<ItemProperty> properties;
  for (auto item = object.constBegin (); item != object.constEnd (); ++item)
    {
      if (item.key ().isEmpty ())
        return std::unexpected (u"%1 has an empty object name."_s.arg (what));
      if (!item.value ().isObject ())
        {
          return std::unexpected (
            u"%1: %2 must be an object of property names and values."_s.arg (
              what, item.key ()));
        }
      const auto item_object = item.value ().toObject ();
      for (
        auto property = item_object.constBegin ();
        property != item_object.constEnd (); ++property)
        {
          if (property.key ().isEmpty ())
            {
              return std::unexpected (
                u"%1: %2 has an empty property name."_s.arg (what, item.key ()));
            }
          properties.push_back (
            ItemProperty{
              .object_name = item.key (),
              .name = property.key (),
              .value = property.value ().toVariant (),
            });
        }
    }
  return properties;
}

} // namespace

std::expected<std::vector<std::filesystem::path>, QString>
find_figure_definitions (const std::filesystem::path &root)
{
  std::error_code error;
  if (!std::filesystem::is_directory (root, error))
    {
      if (error)
        {
          return std::unexpected (
            u"The directory of the figures %1 cannot be read: %2"_s.arg (
              describe_path (root), describe_error (error)));
        }
      return std::unexpected (
        u"The directory of the figures %1 is not a directory."_s.arg (
          describe_path (root)));
    }
  std::error_code iterator_error;
  std::filesystem::recursive_directory_iterator iterator{ root, iterator_error };
  const std::filesystem::recursive_directory_iterator end;
  std::vector<std::filesystem::path>                  files;
  for (; !iterator_error && iterator != end; iterator.increment (iterator_error))
    {
      const bool regular = iterator->is_regular_file (iterator_error);
      if (iterator_error)
        break;
      if (regular && iterator->path ().extension () == ".json")
        files.push_back (iterator->path ());
    }
  if (iterator_error)
    {
      return std::unexpected (
        u"Cannot read the directory of the figures %1: %2"_s.arg (
          describe_path (root), describe_error (iterator_error)));
    }
  std::ranges::sort (files);
  return files;
}

std::expected<FigureDefinition, QString>
load_figure_definition (
  const std::filesystem::path &file,
  const std::filesystem::path &root)
{
  const QString file_text = describe_path (file);
  if (!file.is_absolute () || !root.is_absolute ())
    {
      return std::unexpected (
        u"The figure definition %1 and the directory of the figures must have absolute paths."_s
          .arg (file_text));
    }
  auto relative = file.lexically_relative (root);
  if (
    relative.empty () || relative.is_absolute ()
    || std::ranges::any_of (
      relative, [] (const auto &part) { return part == ".."; }))
    {
      return std::unexpected (
        u"The figure definition %1 is not below the directory of the figures %2."_s
          .arg (file_text, describe_path (root)));
    }
  relative.replace_extension ();

  QFile source (file_text);
  if (!source.open (QIODevice::ReadOnly))
    {
      return std::unexpected (u"Cannot open the figure definition %1: %2"_s.arg (
        file_text, source.errorString ()));
    }
  QJsonParseError error{};
  const auto document = QJsonDocument::fromJson (source.readAll (), &error);
  if (error.error != QJsonParseError::NoError)
    {
      return std::unexpected (
        u"The figure definition %1 is not valid JSON: %2"_s.arg (
          file_text, error.errorString ()));
    }
  if (!document.isObject ())
    {
      return std::unexpected (
        u"The figure definition %1 is not a JSON object."_s.arg (file_text));
    }
  const auto object = document.object ();
  const auto what = [&] (const QString &key) {
    return u"%1: %2"_s.arg (file_text, key);
  };
  for (auto it = object.constBegin (); it != object.constEnd (); ++it)
    {
      const auto known = std::ranges::any_of (
        kDefinitionKeys, [&] (const char * k) { return it.key () == k; });
      if (!known)
        {
          return std::unexpected (
            u"The figure definition %1 has the unknown key \"%2\"."_s.arg (
              file_text, it.key ()));
        }
    }

  FigureDefinition figure;
  figure.name = describe_path (relative);
  figure.title = figure.name;
  if (object.contains (u"title"_s))
    {
      const auto title =
        read_string (object.value (u"title"_s), what (u"title"_s));
      if (!title)
        return std::unexpected (title.error ());
      figure.title = *title;
    }
  if (object.contains (u"window"_s))
    {
      const auto size =
        read_window_size (object.value (u"window"_s), what (u"window"_s));
      if (!size)
        return std::unexpected (size.error ());
      figure.window_size = *size;
    }
  if (object.contains (u"settings"_s))
    {
      auto settings =
        read_settings (object.value (u"settings"_s), what (u"settings"_s));
      if (!settings)
        return std::unexpected (settings.error ());
      figure.settings = std::move (*settings);
    }
  if (object.contains (u"properties"_s))
    {
      auto properties = read_properties (
        object.value (u"properties"_s), what (u"properties"_s));
      if (!properties)
        return std::unexpected (properties.error ());
      figure.properties = std::move (*properties);
    }
  if (object.contains (u"script"_s))
    {
      const auto text =
        read_string (object.value (u"script"_s), what (u"script"_s));
      if (!text)
        return std::unexpected (text.error ());
      const auto script =
        std::filesystem::absolute (
          file.parent_path ()
          / utils::Utf8String::from_qstring (*text).to_path ())
          .lexically_normal ();
      std::error_code lookup_error;
      if (!std::filesystem::is_regular_file (script, lookup_error))
        {
          return std::unexpected (u"%1 names no file: %2"_s.arg (
            what (u"script"_s), describe_path (script)));
        }
      figure.script = script;
    }
  if (object.contains (u"steps"_s))
    {
      auto steps = read_steps (
        object.value (u"steps"_s), what (u"steps"_s), figure.window_size);
      if (!steps)
        return std::unexpected (steps.error ());
      figure.steps = std::move (*steps);
    }
  if (object.contains (u"settle"_s))
    {
      const auto milliseconds = read_integer (
        object.value (u"settle"_s), what (u"settle"_s), 0,
        static_cast<int> (kMaxWaitTime.count ()));
      if (!milliseconds)
        return std::unexpected (milliseconds.error ());
      figure.settle_time = std::chrono::milliseconds{ *milliseconds };
    }
  if (object.contains (u"grab"_s))
    {
      const auto grab = read_grab (
        object.value (u"grab"_s), what (u"grab"_s), figure.window_size);
      if (!grab)
        return std::unexpected (grab.error ());
      figure.grab = *grab;
    }
  if (object.contains (u"band"_s))
    {
      const auto band =
        read_integer (object.value (u"band"_s), what (u"band"_s), 0, kMaxBand);
      if (!band)
        return std::unexpected (band.error ());
      figure.band = *band;
    }
  if (object.contains (u"zoom"_s))
    {
      const auto zoom =
        read_integer (object.value (u"zoom"_s), what (u"zoom"_s), 1, kMaxZoom);
      if (!zoom)
        return std::unexpected (zoom.error ());
      figure.zoom = *zoom;
    }
  const QRect image_rect =
    make_image_rect (figure.grab, figure.window_size, figure.band);
  if (object.contains (u"pointer"_s))
    {
      const auto pointer = read_image_point (
        object.value (u"pointer"_s), what (u"pointer"_s), image_rect);
      if (!pointer)
        return std::unexpected (pointer.error ());
      figure.pointer = *pointer;
    }
  if (object.contains (u"callouts"_s))
    {
      auto callouts = read_callouts (
        object.value (u"callouts"_s), what (u"callouts"_s), image_rect);
      if (!callouts)
        return std::unexpected (callouts.error ());
      figure.callouts = std::move (*callouts);
    }
  // The image holds the grab rectangle, or the whole window, and the band
  // below it, enlarged by the zoom
  const QSize held_size =
    figure.grab ? figure.grab->size () : figure.window_size;
  const QSize image_size = QSize{
    held_size.width (), held_size.height () + figure.band
  } * figure.zoom;
  const qint64 image_pixels =
    static_cast<qint64> (image_size.width ()) * image_size.height ();
  if (image_pixels > kMaxWindowPixels)
    {
      return std::unexpected (
        u"The figure definition %1 has an image of %2 pixels at a zoom of "
        "%3, and an image may have at most %4 pixels."_s.arg (
          file_text, QString::number (image_pixels),
          QString::number (figure.zoom), QString::number (kMaxWindowPixels)));
    }
  if (object.contains (u"tolerance"_s))
    {
      const auto tolerance =
        read_tolerance (object.value (u"tolerance"_s), what (u"tolerance"_s));
      if (!tolerance)
        return std::unexpected (tolerance.error ());
      figure.tolerance = *tolerance;
    }
  if (object.contains (u"manual"_s))
    {
      const auto name =
        read_string (object.value (u"manual"_s), what (u"manual"_s));
      if (!name)
        return std::unexpected (name.error ());
      if (const auto checked = check_manual_file_name (*name); !checked)
        {
          return std::unexpected (
            u"%1: %2"_s.arg (what (u"manual"_s), checked.error ()));
        }
      figure.manual_file_name = *name;
    }
  return figure;
}

std::expected<void, QString>
check_manual_file_name (const QString &file_name)
{
  const auto name = utils::Utf8String::from_qstring (file_name).to_path ();
  if (
    name.empty () || name.has_root_name () || name.has_root_directory ()
    || name.has_parent_path () || name.extension () != ".png"
    || name.stem ().empty ())
    {
      return std::unexpected (
        u"The name of an image of the manual must be a file name that ends "
        "with .png and has no directory: \"%1\"."_s.arg (file_name));
    }
  return {};
}

std::expected<std::filesystem::path, QString>
make_manual_path (
  const std::filesystem::path &manual_root,
  const QString               &file_name)
{
  if (const auto checked = check_manual_file_name (file_name); !checked)
    return std::unexpected (checked.error ());
  return manual_root / utils::Utf8String::from_qstring (file_name).to_path ();
}

std::expected<void, QString>
apply_settings (utils::AppSettings &settings, const FigureDefinition &figure)
{
  const auto &meta = *settings.metaObject ();
  for (const auto &setting : figure.settings)
    {
      const auto property = find_setting_property (meta, setting.name);
      if (!property)
        {
          return std::unexpected (property.error ());
        }
      if (!property->write (&settings, setting.value))
        {
          return std::unexpected (
            u"The setting \"%1\" was not set to \"%2\"."_s.arg (
              setting.name, setting.value.toString ()));
        }
    }
  return {};
}

std::expected<void, QString>
apply_item_properties (QQuickWindow &window, const FigureDefinition &figure)
{
  for (const auto &item_property : figure.properties)
    {
      const auto items =
        window.findChildren<QQuickItem *> (item_property.object_name);
      if (items.isEmpty ())
        {
          return std::unexpected (
            u"The project window has no item with the object name \"%1\"."_s
              .arg (item_property.object_name));
        }
      for (auto * item : items)
        {
          const auto * meta = item->metaObject ();
          const auto   name = item_property.name.toUtf8 ();
          const auto   index = meta->indexOfProperty (name.constData ());
          if (index < 0)
            {
              return std::unexpected (
                u"The item \"%1\" has no property \"%2\"."_s.arg (
                  item_property.object_name, item_property.name));
            }
          const auto property = meta->property (index);
          if (!property.isWritable ())
            {
              return std::unexpected (
                u"The property \"%1\" of the item \"%2\" cannot be written."_s
                  .arg (item_property.name, item_property.object_name));
            }
          auto value = item_property.value;
          if (
            !value.convert (property.metaType ())
            || !property.write (item, value))
            {
              return std::unexpected (
                u"The property \"%1\" of the item \"%2\" was not set to \"%3\"."_s
                  .arg (
                    item_property.name, item_property.object_name,
                    item_property.value.toString ()));
            }
        }
    }
  return {};
}

} // namespace zrythm::capture
