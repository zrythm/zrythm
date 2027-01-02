// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <chrono>
#include <expected>
#include <filesystem>
#include <optional>
#include <vector>

#include "utils/app_settings.h"

#include <QKeySequence>
#include <QMetaType>
#include <QPoint>
#include <QQuickWindow>
#include <QRect>
#include <QSize>
#include <QString>
#include <QVariant>
#include <QtGlobal>

#include "helpers/visual_capture.h"

namespace zrythm::capture
{

/**
 * @brief Size of the project window of a figure whose definition names
 * none.
 */
inline constexpr QSize kDefaultWindowSize{ 1280, 720 };

/**
 * @brief Largest number of pixels of the window of a figure.
 */
inline constexpr qint64 kMaxWindowPixels{ qint64{ 3840 } * 2160 };

/**
 * @brief Largest difference of one channel (red, green, blue or alpha) that a
 * figure accepts without a tolerance of its own. Two captures of one figure
 * under the software renderer differ at the edges of text by up to 3 of 255.
 */
inline constexpr int kDefaultChannelTolerance{ 4 };

/**
 * @brief Largest share of pixels that may differ by more than the channel
 * tolerance. A 16x16 pixel icon that changes color differs in 0.03 % of
 * the pixels of a 1280x720 window.
 */
inline constexpr double kDefaultMaxDifferingShare{ 0.0001 };

/**
 * @brief Largest factor by which a figure enlarges the part of the window
 * that its image holds.
 */
inline constexpr int kMaxZoom{ 8 };

/**
 * @brief Largest height of the band that a figure puts below the part of
 * the window that its image holds, in pixels.
 */
inline constexpr int kMaxBand{ 1000 };

/**
 * @brief Largest number of a callout of a figure.
 */
inline constexpr int kMaxCalloutNumber{ 99 };

/**
 * @brief Largest number of times that a step posts one message.
 */
inline constexpr int kMaxNotificationCount{ 99 };

/**
 * @brief Longest settle time or wait that a figure definition may name.
 */
inline constexpr std::chrono::milliseconds kMaxWaitTime{ 60'000 };

/**
 * @brief The kind of a message that a step posts to the user.
 */
enum class NotificationKind
{
  Info,
  Success,
  Warning,
  Error,
};

/**
 * @brief A message that a step posts to the notification center.
 */
struct NotificationMessage
{
  NotificationKind kind{ NotificationKind::Info };
  /** @brief Short summary of the message. */
  QString title;
  /** @brief Longer explanation of the message. */
  QString detail;
  /** @brief Groups the messages that one toast counts as its repeats. */
  QString tag;
  /** @brief Number of times the message is posted. */
  int count{ 1 };
};

/**
 * @brief A number that a property of the items with an object name must
 * reach.
 */
struct ItemPropertyTarget
{
  /** @brief Object name of the items. */
  QString object_name;
  /** @brief Name of the property. */
  QString name;
  /** @brief The smallest value of the property that ends a wait. */
  double at_least{};
};

/**
 * @brief One action on the window of a figure.
 */
struct Step
{
  enum class Kind
  {
    /** @brief Presses and releases the left button at the position. */
    Click,
    /** @brief Presses and releases the left button twice at the position. */
    DoubleClick,
    /** @brief Presses and releases the right button at the position. */
    RightClick,
    /** @brief Presses the left button at the position. */
    Press,
    /** @brief Moves the pointer to the position. */
    Move,
    /** @brief Releases the left button at the position. */
    Release,
    /** @brief Presses the left button at the position, moves to the end
     * position and releases it there. */
    Drag,
    /** @brief Presses the left button at the position, moves to the end
     * position and holds the button there while the image of the figure
     * is taken. Then the drag is cancelled. The step must be the last
     * step of the figure. */
    HoldDrag,
    /** @brief Presses and releases the keys of the key sequence. */
    Key,
    /** @brief Lets the event loop run for the time. */
    Wait,
    /** @brief Posts a message to the notification center. */
    Notify,
    /** @brief Waits until a property of the items with an object name is
     * at least a value. */
    WaitFor,
  };

  Kind kind{};
  /** @brief Position of the pointer action, in window coordinates. */
  QPoint position{};
  /** @brief End position of a drag or a held drag, in window
   * coordinates. */
  QPoint end_position{};
  /** @brief Keys of a key action. */
  QKeySequence key_sequence{};
  /** @brief Time of a wait step. */
  std::chrono::milliseconds wait_time{};
  /** @brief The message of a notify step. */
  std::optional<NotificationMessage> notification;
  /** @brief The property that a waitFor step waits for. */
  std::optional<ItemPropertyTarget> target;
};

/**
 * @brief A number that the image of a figure draws at a position of the
 * window.
 */
struct Callout
{
  /** @brief The number. */
  int number{};
  /** @brief Position of the center of the number, in window coordinates. */
  QPoint position;
};

/**
 * @brief The value of one setting of the application.
 */
struct SettingValue
{
  /** @brief Name of the property of AppSettings. */
  QString name;
  /** @brief The value, in the type of the property. */
  QVariant value;
};

/**
 * @brief The value of one property of an item of the project window.
 */
struct ItemProperty
{
  /** @brief Object name of the item. */
  QString object_name;
  /** @brief Name of the property. */
  QString name;
  /** @brief The value in its JSON type. It is converted to the type of the
   * property when it is written. */
  QVariant value;
};

/**
 * @brief One figure: what the application shows and which part of its
 * window the image of the figure holds.
 */
struct FigureDefinition
{
  /** @brief Path of the definition file below the directory of the figures,
   * without the extension, for example "interface/toolbar". */
  QString name;
  /** @brief Title, for the list of the figures. */
  QString title;
  /** @brief Size of the project window, in pixels. */
  QSize window_size{ kDefaultWindowSize };
  /** @brief Settings that are written before the application starts. */
  std::vector<SettingValue> settings;
  /** @brief Properties that are written on the items of the project window
   * with these object names, once the window exists. */
  std::vector<ItemProperty> properties;
  /** @brief Script that puts the project in its state. */
  std::optional<std::filesystem::path> script;
  /** @brief Actions on the window, in their order. */
  std::vector<Step> steps;
  /** @brief Time for animations before the image is taken. */
  std::chrono::milliseconds settle_time{};
  /** @brief Position of the pointer that the image shows, in window
   * coordinates. */
  std::optional<QPoint> pointer;
  /** @brief Part of the window that the image holds, in window
   * coordinates. The image holds the whole window when this is none. */
  std::optional<QRect> grab;
  /** @brief Height of a band below the part of the window that the image
   * holds, in pixels. The band has the color of the top left pixel of that
   * part, and callouts and the pointer may lie in it. */
  int band{};
  /** @brief Factor by which the part of the window is enlarged. */
  int zoom{ 1 };
  /** @brief Numbers that the image draws at positions of the window. */
  std::vector<Callout> callouts;
  /** @brief Difference from the golden image that still counts as
   * equal. */
  test_helpers::GoldenTolerance tolerance{
    .channel = kDefaultChannelTolerance,
    .max_differing_share = kDefaultMaxDifferingShare,
  };
  /** @brief Name of the image of the figure in the directory of the images
   * of the manual. The figure has no image in the manual when this is
   * none. */
  std::optional<QString> manual_file_name;
};

/**
 * @brief Returns the files of the figure definitions below @p root: every
 * file with the extension .json, in path order.
 *
 * @param root The directory of the figures.
 * @return The files, or the reason when @p root is not a directory or a
 * directory below it cannot be read.
 */
[[nodiscard]] std::expected<std::vector<std::filesystem::path>, QString>
find_figure_definitions (const std::filesystem::path &root);

/**
 * @brief Reads the figure definition @p file.
 *
 * Every value is checked: a key that is unknown, a value of the wrong type
 * or a value outside the window or the image is refused with its reason.
 * The value of a property of an item is a JSON value; the tool converts it
 * to the type of the property when it writes the property to the item.
 *
 * @param file The definition file. Its path must be absolute and lie below
 * @p root.
 * @param root The directory of the figures. Its path must be absolute. The
 * name of the figure is the path of @p file below @p root.
 * @return The definition, or the reason when a path is not absolute, the
 * file is not below @p root, the file cannot be read, is not a JSON object,
 * or holds an invalid value.
 */
[[nodiscard]] std::expected<FigureDefinition, QString>
load_figure_definition (
  const std::filesystem::path &file,
  const std::filesystem::path &root);

/**
 * @brief Checks the name of an image of the manual.
 *
 * @param file_name The name.
 * @return Nothing, or the reason when the name is empty, holds a directory
 * or a root, or is no file name with the extension .png.
 */
[[nodiscard]] std::expected<void, QString>
check_manual_file_name (const QString &file_name);

/**
 * @brief Returns the path of the image of a figure in the directory of the
 * images of the manual.
 *
 * @param manual_root The directory of the images of the manual.
 * @param file_name The name of the image, as check_manual_file_name()
 * accepts it.
 * @return The path, or the reason when the name is not accepted.
 */
[[nodiscard]] std::expected<std::filesystem::path, QString>
make_manual_path (
  const std::filesystem::path &manual_root,
  const QString               &file_name);

/**
 * @brief Writes the settings of @p figure to @p settings.
 *
 * @param settings The settings of the application.
 * @param figure The figure, for its settings.
 * @return Nothing, or the reason when a setting of the figure is not a
 * writable property of @p settings or its value was not written.
 */
[[nodiscard]] std::expected<void, QString>
apply_settings (utils::AppSettings &settings, const FigureDefinition &figure);

/**
 * @brief Writes the properties of @p figure on the items of @p window.
 *
 * Every item below @p window with the object name of a property receives
 * that property.
 *
 * @param window The project window.
 * @param figure The figure, for its properties.
 * @return Nothing, or the reason when no item has an object name of the
 * figure, an item has no such property, the property cannot be written,
 * or the value was not written.
 */
[[nodiscard]] std::expected<void, QString>
apply_item_properties (QQuickWindow &window, const FigureDefinition &figure);

} // namespace zrythm::capture
