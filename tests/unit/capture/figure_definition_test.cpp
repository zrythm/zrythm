// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <array>
#include <chrono>
#include <expected>
#include <filesystem>
#include <memory>
#include <ranges>
#include <utility>

#include "utils/app_settings.h"
#include "utils/io_utils.h"
#include "utils/user_directories.h"
#include "utils/utf8_string.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIODevice>
#include <QKeySequence>
#include <QPoint>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include "helpers/in_memory_settings_backend.h"
#include "helpers/scoped_env_var.h"
#include "helpers/scoped_qguiapplication.h"

#include "capture/figure_definition.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace zrythm::capture
{

namespace
{

using namespace Qt::StringLiterals;
using ::testing::ElementsAre;
using ::testing::HasSubstr;

/** @brief A definition that names every key. */
const QString kCompleteDefinition = QString::fromUtf8 (R"json({
  "title": "Main toolbar",
  "manual": "main-toolbar.png",
  "window": { "width": 1000, "height": 700 },
  "settings": {
    "themeMode": "Light",
    "leftPanelVisible": false,
    "metronomeVolume": 0.5,
    "undoStackLength": 64
  },
  "properties": {
    "dspLoadIndicator": { "fixedLoad": 35 },
    "editor": { "title": "Piano roll", "visible": false }
  },
  "script": "toolbar.js",
  "steps": [
    { "click": [10, 20] },
    { "doubleClick": [3, 4] },
    { "rightClick": [5, 6] },
    { "press": [1, 2] },
    { "move": [30, 40] },
    { "release": [31, 41] },
    { "drag": [[1, 2], [3, 4]] },
    { "key": "Ctrl+S" },
    { "wait": 250 },
    { "notify": { "severity": "warning", "title": "Disk almost full", "detail": "3 GB are left", "tag": "disk", "count": 3 } },
    { "waitFor": { "item": "recordingIndicator", "property": "opacity", "atLeast": 0.99 } },
    { "holdDrag": [[5, 6], [7, 8]] }
  ],
  "settle": 300,
  "pointer": [20, 30],
  "grab": { "x": 1, "y": 2, "width": 30, "height": 40 },
  "band": 8,
  "zoom": 2,
  "callouts": [
    { "number": 1, "at": [10, 20] },
    { "number": 2, "at": [30, 40] }
  ],
  "tolerance": { "channel": 7, "share": 0.02 }
})json");

/**
 * @brief A temporary directory tree that holds figure definitions.
 */
class DefinitionFiles
{
public:
  DefinitionFiles ()
      : directory_ (
          utils::io::make_tmp_dir (u"zrythm-figure-definitions-XXXXXX"_s))
  {
  }

  /** @brief The directory of the figures. */
  [[nodiscard]] std::filesystem::path root () const
  {
    return path_of (QString{});
  }

  /** @brief Writes @p contents to the file at @p relative_path below the
   * root, and creates the directories on the way. */
  std::filesystem::path
  write (const QString &relative_path, const QByteArray &contents) const
  {
    const auto file_text = QDir (directory_->path ()).filePath (relative_path);
    QDir{}.mkpath (QFileInfo (file_text).path ());
    QFile file (file_text);
    EXPECT_TRUE (file.open (QIODevice::WriteOnly))
      << file.errorString ().toStdString ();
    EXPECT_EQ (file.write (contents), contents.size ());
    return utils::Utf8String::from_qstring (file_text).to_path ();
  }

  /** @brief Writes @p contents to the file at @p relative_path below the
   * root. */
  std::filesystem::path
  write (const QString &relative_path, const QString &contents) const
  {
    return write (relative_path, contents.toUtf8 ());
  }

  /** @brief The path of @p relative_path below the root. */
  [[nodiscard]] std::filesystem::path
  path_of (const QString &relative_path) const
  {
    return utils::Utf8String::
      from_qstring (QDir (directory_->path ()).filePath (relative_path))
        .to_path ();
  }

private:
  std::unique_ptr<QTemporaryDir> directory_;
};

/** @brief Returns @p text with the first @p from replaced by @p to. */
QString
replaced (const QString &text, const QString &from, const QString &to)
{
  EXPECT_TRUE (text.contains (from));
  QString result = text;
  result.replace (result.indexOf (from), from.size (), to);
  return result;
}

class FigureDefinitionTest : public ::testing::Test
{
protected:
  /** @brief Writes the definition @p text to interface/toolbar.json, with
   * its script, and returns the loaded definition. */
  std::expected<FigureDefinition, QString>
  load (const QString &text = kCompleteDefinition)
  {
    files_.write (u"interface/toolbar.js"_s, u"// script"_s);
    const auto file = files_.write (u"interface/toolbar.json"_s, text);
    return load_figure_definition (file, files_.root ());
  }

  DefinitionFiles files_;
};

TEST_F (FigureDefinitionTest, ReadsEveryKey)
{
  const auto figure = load ();
  ASSERT_TRUE (figure) << figure.error ().toStdString ();

  EXPECT_EQ (figure->name, u"interface/toolbar"_s);
  EXPECT_EQ (figure->title, u"Main toolbar"_s);
  EXPECT_EQ (figure->manual_file_name, u"main-toolbar.png"_s);
  EXPECT_EQ (figure->window_size, QSize (1000, 700));
  EXPECT_EQ (figure->script, files_.path_of (u"interface/toolbar.js"_s));
  EXPECT_EQ (figure->settle_time, std::chrono::milliseconds{ 300 });
  EXPECT_EQ (figure->pointer, QPoint (20, 30));
  EXPECT_EQ (figure->grab, QRect (1, 2, 30, 40));
  EXPECT_EQ (figure->band, 8);
  EXPECT_EQ (figure->zoom, 2);
  ASSERT_EQ (figure->callouts.size (), 2u);
  EXPECT_EQ (figure->callouts[0].number, 1);
  EXPECT_EQ (figure->callouts[0].position, QPoint (10, 20));
  EXPECT_EQ (figure->callouts[1].number, 2);
  EXPECT_EQ (figure->callouts[1].position, QPoint (30, 40));
  EXPECT_EQ (figure->tolerance.channel, 7);
  EXPECT_DOUBLE_EQ (figure->tolerance.max_differing_share, 0.02);

  ASSERT_EQ (figure->settings.size (), 4u);
  // A JSON object holds its keys in name order
  const std::array names{
    u"leftPanelVisible"_s,
    u"metronomeVolume"_s,
    u"themeMode"_s,
    u"undoStackLength"_s,
  };
  for (const auto index : std::views::iota (0uz, names.size ()))
    {
      EXPECT_EQ (figure->settings[index].name, names[index]);
    }
  EXPECT_EQ (
    figure->settings[2].value.value<utils::AppSettings::ThemeMode> (),
    utils::AppSettings::ThemeMode::Light);
  EXPECT_FALSE (figure->settings[0].value.toBool ());
  EXPECT_DOUBLE_EQ (figure->settings[1].value.toDouble (), 0.5);
  EXPECT_EQ (figure->settings[3].value.toInt (), 64);

  // A JSON object holds its keys in name order
  ASSERT_EQ (figure->properties.size (), 3u);
  EXPECT_EQ (figure->properties[0].object_name, u"dspLoadIndicator"_s);
  EXPECT_EQ (figure->properties[0].name, u"fixedLoad"_s);
  EXPECT_EQ (figure->properties[0].value.toInt (), 35);
  EXPECT_EQ (figure->properties[1].object_name, u"editor"_s);
  EXPECT_EQ (figure->properties[1].name, u"title"_s);
  EXPECT_EQ (figure->properties[1].value.toString (), u"Piano roll"_s);
  EXPECT_EQ (figure->properties[2].object_name, u"editor"_s);
  EXPECT_EQ (figure->properties[2].name, u"visible"_s);
  EXPECT_FALSE (figure->properties[2].value.toBool ());

  ASSERT_EQ (figure->steps.size (), 12u);
  const std::array kinds{
    Step::Kind::Click,  Step::Kind::DoubleClick, Step::Kind::RightClick,
    Step::Kind::Press,  Step::Kind::Move,        Step::Kind::Release,
    Step::Kind::Drag,   Step::Kind::Key,         Step::Kind::Wait,
    Step::Kind::Notify, Step::Kind::WaitFor,     Step::Kind::HoldDrag,
  };
  for (const auto index : std::views::iota (0uz, kinds.size ()))
    {
      EXPECT_EQ (figure->steps[index].kind, kinds[index]) << index;
    }
  EXPECT_EQ (figure->steps[0].position, QPoint (10, 20));
  EXPECT_EQ (figure->steps[5].position, QPoint (31, 41));
  EXPECT_EQ (figure->steps[6].position, QPoint (1, 2));
  EXPECT_EQ (figure->steps[6].end_position, QPoint (3, 4));
  EXPECT_EQ (
    figure->steps[7].key_sequence,
    QKeySequence (u"Ctrl+S"_s, QKeySequence::PortableText));
  EXPECT_EQ (figure->steps[8].wait_time, std::chrono::milliseconds{ 250 });
  ASSERT_TRUE (figure->steps[9].notification.has_value ());
  EXPECT_EQ (figure->steps[9].notification->kind, NotificationKind::Warning);
  EXPECT_EQ (figure->steps[9].notification->title, u"Disk almost full"_s);
  EXPECT_EQ (figure->steps[9].notification->detail, u"3 GB are left"_s);
  EXPECT_EQ (figure->steps[9].notification->tag, u"disk"_s);
  EXPECT_EQ (figure->steps[9].notification->count, 3);
  ASSERT_TRUE (figure->steps[10].target.has_value ());
  EXPECT_EQ (figure->steps[10].target->object_name, u"recordingIndicator"_s);
  EXPECT_EQ (figure->steps[10].target->name, u"opacity"_s);
  EXPECT_DOUBLE_EQ (figure->steps[10].target->at_least, 0.99);
  EXPECT_EQ (figure->steps[11].position, QPoint (5, 6));
  EXPECT_EQ (figure->steps[11].end_position, QPoint (7, 8));
}

TEST_F (FigureDefinitionTest, UsesTheDefaultsForTheMissingKeys)
{
  const auto figure = load (uR"({ "title": "Overview" })"_s);
  ASSERT_TRUE (figure) << figure.error ().toStdString ();
  EXPECT_EQ (figure->window_size, kDefaultWindowSize);
  EXPECT_TRUE (figure->settings.empty ());
  EXPECT_TRUE (figure->properties.empty ());
  EXPECT_FALSE (figure->script.has_value ());
  EXPECT_TRUE (figure->steps.empty ());
  EXPECT_EQ (figure->settle_time, std::chrono::milliseconds{});
  EXPECT_FALSE (figure->pointer.has_value ());
  EXPECT_FALSE (figure->grab.has_value ());
  EXPECT_EQ (figure->band, 0);
  EXPECT_EQ (figure->zoom, 1);
  EXPECT_TRUE (figure->callouts.empty ());
  EXPECT_FALSE (figure->manual_file_name.has_value ());
  EXPECT_EQ (figure->tolerance.channel, kDefaultChannelTolerance);
  EXPECT_DOUBLE_EQ (
    figure->tolerance.max_differing_share, kDefaultMaxDifferingShare);
}

TEST_F (FigureDefinitionTest, NamesTheFigureAfterItsFileWithoutATitle)
{
  const auto figure = load (uR"({ "settle": 10 })"_s);
  ASSERT_TRUE (figure) << figure.error ().toStdString ();
  EXPECT_EQ (figure->name, u"interface/toolbar"_s);
  EXPECT_EQ (figure->title, u"interface/toolbar"_s);
}

TEST_F (FigureDefinitionTest, RefusesAnUnknownKey)
{
  const auto figure = load (uR"({ "titel": "Overview" })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("\"titel\""));
}

TEST_F (FigureDefinitionTest, RefusesASettingThatIsNoSetting)
{
  const auto figure = load (uR"({ "settings": { "noSuchSetting": true } })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("noSuchSetting"));
}

TEST_F (FigureDefinitionTest, KeepsTheDefaultShareWhenOnlyTheChannelIsGiven)
{
  const auto figure = load (uR"({ "tolerance": { "channel": 0 } })"_s);
  ASSERT_TRUE (figure) << figure.error ().toStdString ();
  EXPECT_EQ (figure->tolerance.channel, 0);
  EXPECT_DOUBLE_EQ (
    figure->tolerance.max_differing_share, kDefaultMaxDifferingShare);
}

TEST_F (FigureDefinitionTest, RefusesPropertiesThatAreNoObject)
{
  const auto figure = load (uR"({ "properties": [] })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("properties"));
}

TEST_F (FigureDefinitionTest, RefusesAnItemWithoutProperties)
{
  const auto figure = load (uR"({ "properties": { "editor": 3 } })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("editor"));
}

TEST_F (FigureDefinitionTest, RefusesAnEmptyObjectName)
{
  const auto figure = load (uR"({ "properties": { "": { "width": 3 } } })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("empty object name"));
}

TEST_F (FigureDefinitionTest, RefusesAnEmptyPropertyName)
{
  const auto figure = load (uR"({ "properties": { "editor": { "": 3 } } })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (
    figure.error ().toStdString (), HasSubstr ("empty property name"));
}

TEST_F (FigureDefinitionTest, RefusesAZoomOutsideItsRange)
{
  const auto figure = load (uR"({ "zoom": 9 })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("zoom"));
}

TEST_F (FigureDefinitionTest, RefusesAZoomThatMakesTheImageTooLarge)
{
  const auto figure =
    load (uR"({ "window": { "width": 1000, "height": 700 }, "zoom": 8 })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("pixels"));
}

TEST_F (FigureDefinitionTest, RefusesACalloutWithAnUnknownKey)
{
  const auto figure = load (
    uR"({ "callouts": [ { "number": 1, "at": [1, 1], "color": "red" } ] })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("color"));
}

TEST_F (FigureDefinitionTest, RefusesACalloutNumberOutsideItsRange)
{
  const auto figure =
    load (uR"({ "callouts": [ { "number": 0, "at": [1, 1] } ] })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("number"));
}

TEST_F (FigureDefinitionTest, RefusesACalloutOutsideTheImage)
{
  const auto figure =
    load (uR"({ "callouts": [ { "number": 1, "at": [1280, 720] } ] })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("image"));
}

TEST_F (FigureDefinitionTest, RefusesACalloutOutsideTheImageOfTheGrab)
{
  const auto figure = load (
    uR"({ "grab": { "x": 0, "y": 0, "width": 10, "height": 10 }, "callouts": [ { "number": 1, "at": [20, 20] } ] })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("image"));
}

TEST_F (FigureDefinitionTest, AcceptsACalloutInTheBand)
{
  const auto figure = load (
    uR"({ "grab": { "x": 0, "y": 0, "width": 10, "height": 10 }, "band": 5, "callouts": [ { "number": 1, "at": [5, 14] } ] })"_s);
  ASSERT_TRUE (figure) << figure.error ().toStdString ();
  EXPECT_EQ (figure->grab, QRect (0, 0, 10, 10));
  EXPECT_EQ (figure->band, 5);
  EXPECT_EQ (figure->callouts[0].position, QPoint (5, 14));
}

TEST_F (FigureDefinitionTest, RefusesACalloutBeyondTheBand)
{
  const auto figure = load (
    uR"({ "grab": { "x": 0, "y": 0, "width": 10, "height": 10 }, "band": 5, "callouts": [ { "number": 1, "at": [5, 15] } ] })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("image"));
}

TEST_F (FigureDefinitionTest, AcceptsACalloutInTheBandBelowTheWindow)
{
  const auto figure = load (
    uR"({ "band": 10, "callouts": [ { "number": 1, "at": [50, 725] } ] })"_s);
  ASSERT_TRUE (figure) << figure.error ().toStdString ();
  EXPECT_EQ (figure->callouts[0].position, QPoint (50, 725));
}

TEST_F (FigureDefinitionTest, RefusesAPointerOutsideTheImage)
{
  const auto figure = load (
    uR"({ "grab": { "x": 0, "y": 0, "width": 10, "height": 10 }, "pointer": [20, 20] })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("image"));
}

TEST_F (FigureDefinitionTest, AcceptsAPointerInTheBand)
{
  const auto figure = load (
    uR"({ "grab": { "x": 0, "y": 0, "width": 10, "height": 10 }, "band": 5, "pointer": [5, 14] })"_s);
  ASSERT_TRUE (figure) << figure.error ().toStdString ();
  EXPECT_EQ (figure->pointer, QPoint (5, 14));
}

TEST_F (FigureDefinitionTest, RefusesAPointerBeyondTheBand)
{
  const auto figure = load (
    uR"({ "grab": { "x": 0, "y": 0, "width": 10, "height": 10 }, "band": 5, "pointer": [5, 15] })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("image"));
}

TEST_F (FigureDefinitionTest, RefusesABandOutsideItsRange)
{
  const auto figure = load (uR"({ "band": 1001 })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("band"));
}

TEST_F (FigureDefinitionTest, RefusesABandThatMakesTheImageTooLarge)
{
  const auto figure =
    load (uR"({ "window": { "width": 3840, "height": 2160 }, "band": 1 })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("pixels"));
}

TEST_F (FigureDefinitionTest, RefusesACalloutNumberThatIsUsedTwice)
{
  const auto figure = load (
    uR"({ "callouts": [ { "number": 1, "at": [1, 1] }, { "number": 1, "at": [2, 2] } ] })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("twice"));
}

TEST_F (FigureDefinitionTest, UsesTheDefaultsOfANotification)
{
  const auto figure = load (
    uR"({ "steps": [ { "notify": { "severity": "success", "title": "Saved" } } ] })"_s);
  ASSERT_TRUE (figure) << figure.error ().toStdString ();
  ASSERT_EQ (figure->steps.size (), 1u);
  ASSERT_TRUE (figure->steps[0].notification.has_value ());
  EXPECT_EQ (figure->steps[0].notification->kind, NotificationKind::Success);
  EXPECT_EQ (figure->steps[0].notification->title, u"Saved"_s);
  EXPECT_TRUE (figure->steps[0].notification->detail.isEmpty ());
  EXPECT_TRUE (figure->steps[0].notification->tag.isEmpty ());
  EXPECT_EQ (figure->steps[0].notification->count, 1);
}

TEST_F (FigureDefinitionTest, RefusesANotificationWithAnUnknownSeverity)
{
  const auto figure = load (
    uR"({ "steps": [ { "notify": { "severity": "critical", "title": "Stopped" } } ] })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("severity"));
}

TEST_F (FigureDefinitionTest, RefusesANotificationWithoutATitle)
{
  const auto figure =
    load (uR"({ "steps": [ { "notify": { "severity": "info" } } ] })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("title"));
}

TEST_F (FigureDefinitionTest, RefusesANotificationCountOutsideItsRange)
{
  const auto figure = load (
    uR"({ "steps": [ { "notify": { "severity": "info", "title": "Saved", "count": 0 } } ] })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("count"));
}

TEST_F (FigureDefinitionTest, RefusesAWaitForWithoutAnItem)
{
  const auto figure = load (
    uR"({ "steps": [ { "waitFor": { "property": "opacity", "atLeast": 1 } } ] })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("item"));
}

TEST_F (FigureDefinitionTest, RefusesAWaitForWithoutANumber)
{
  const auto figure = load (
    uR"({ "steps": [ { "waitFor": { "item": "meter", "property": "opacity", "atLeast": "high" } } ] })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("atLeast"));
}

TEST_F (FigureDefinitionTest, RefusesAPropertyOfTheBaseClassAsASetting)
{
  const auto figure = load (uR"({ "settings": { "objectName": "x" } })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("objectName"));
}

TEST_F (FigureDefinitionTest, RefusesASettingValueOfTheWrongType)
{
  const auto figure =
    load (uR"({ "settings": { "undoStackLength": "many" } })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("undoStackLength"));
}

TEST_F (FigureDefinitionTest, ReadsAFloatSetting)
{
  const auto figure = load (uR"({ "settings": { "monitorVolume": 0.25 } })"_s);
  ASSERT_TRUE (figure) << figure.error ().toStdString ();
  ASSERT_EQ (figure->settings.size (), 1u);
  EXPECT_FLOAT_EQ (figure->settings[0].value.toFloat (), 0.25f);
}

TEST_F (FigureDefinitionTest, RefusesAFloatSettingBeyondTheRangeOfAFloat)
{
  const auto figure = load (uR"({ "settings": { "monitorVolume": 1e39 } })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("monitorVolume"));
}

TEST_F (FigureDefinitionTest, RefusesAnEnumValueThatIsNoName)
{
  const auto figure = load (uR"({ "settings": { "themeMode": "Noon" } })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("Noon"));
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("Dark"));
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("Light"));
}

TEST_F (FigureDefinitionTest, RefusesAPointerActionOutsideTheWindow)
{
  const auto figure =
    load (replaced (kCompleteDefinition, u"[10, 20]"_s, u"[1000, 20]"_s));
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("click"));
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("1000x700"));
}

TEST_F (FigureDefinitionTest, RefusesAPointerActionAtTheOrigin)
{
  const auto figure =
    load (replaced (kCompleteDefinition, u"[10, 20]"_s, u"[0, 0]"_s));
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("[0, 0]"));
}

TEST_F (FigureDefinitionTest, AcceptsAPointerPositionAtTheOrigin)
{
  const auto figure = load (uR"({ "pointer": [0, 0] })"_s);
  ASSERT_TRUE (figure) << figure.error ().toStdString ();
  EXPECT_EQ (figure->pointer, QPoint ());
}

TEST_F (FigureDefinitionTest, RefusesAScriptThatIsNoFile)
{
  const auto figure =
    load (replaced (kCompleteDefinition, u"toolbar.js"_s, u"missing.js"_s));
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("missing.js"));
}

TEST_F (FigureDefinitionTest, RefusesAnUnknownKeyOfTheWindow)
{
  const auto figure = load (uR"({ "window": { "width": 100, "hight": 50 } })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("hight"));
}

TEST_F (FigureDefinitionTest, RefusesAnUnknownKeyOfTheGrabRectangle)
{
  const auto figure = load (
    uR"({ "grab": { "x": 0, "y": 0, "width": 10, "height": 10, "zoom": 2 } })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("zoom"));
}

TEST_F (FigureDefinitionTest, RefusesAGrabPartBeyondTheWindow)
{
  const auto figure = load (
    uR"({ "grab": { "x": 2147483647, "y": 0, "width": 10, "height": 10 } })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("x"));
}

TEST_F (FigureDefinitionTest, RefusesAGrabRectangleThatLeavesTheWindow)
{
  const auto figure = load (
    uR"({ "grab": { "x": 1270, "y": 0, "width": 100, "height": 10 } })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("window"));
}

TEST_F (FigureDefinitionTest, RefusesASettleTimeBeyondTheLongestTime)
{
  const auto figure = load (uR"({ "settle": 60001 })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("settle"));
}

TEST_F (FigureDefinitionTest, RefusesAWaitBeyondTheLongestTime)
{
  const auto figure = load (uR"({ "steps": [ { "wait": 60001 } ] })"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("wait"));
}

TEST_F (FigureDefinitionTest, RefusesAFileThatIsNoJson)
{
  const auto figure = load (u"{ not json"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("not valid JSON"));
}

TEST_F (FigureDefinitionTest, RefusesAFileThatIsNoJsonObject)
{
  const auto figure = load (u"[1, 2]"_s);
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("JSON object"));
}

TEST_F (FigureDefinitionTest, RefusesAManualFileNameWithADirectory)
{
  const auto figure = load (
    replaced (kCompleteDefinition, u"main-toolbar.png"_s, u"img/a.png"_s));
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("manual"));
}

TEST (CheckManualFileName, AcceptsAFileNameWithThePngExtension)
{
  EXPECT_TRUE (check_manual_file_name (u"interface-toolbar.png"_s));
}

TEST (CheckManualFileName, RefusesNamesThatAreNoPngFileName)
{
  const std::array names{
    u""_s,
    u".png"_s,
    u"toolbar.jpg"_s,
    u"img/toolbar.png"_s,
    u"../toolbar.png"_s,
    u"/toolbar.png"_s,
    u"toolbar.png/"_s,
  };
  for (const auto &name : names)
    {
      EXPECT_FALSE (check_manual_file_name (name)) << name.toStdString ();
    }
}

TEST (MakeManualPath, PutsTheImageBelowTheManualDirectory)
{
  const auto path =
    make_manual_path (std::filesystem::path{ "/manual" }, u"toolbar.png"_s);
  ASSERT_TRUE (path) << path.error ().toStdString ();
  EXPECT_EQ (*path, std::filesystem::path{ "/manual" } / "toolbar.png");
}

TEST (MakeManualPath, RefusesANameWithADirectory)
{
  EXPECT_FALSE (make_manual_path (
    std::filesystem::path{ "/manual" }, u"img/toolbar.png"_s));
}

TEST_F (FigureDefinitionTest, RefusesAStepWithTwoActions)
{
  const auto figure = load (replaced (
    kCompleteDefinition, u"{ \"wait\": 250 }"_s,
    u"{ \"wait\": 250, \"click\": [1, 1] }"_s));
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("exactly one action"));
}

TEST_F (FigureDefinitionTest, RefusesAStepAfterAHeldDrag)
{
  const auto figure = load (replaced (
    kCompleteDefinition, u"{ \"holdDrag\": [[5, 6], [7, 8]] }"_s,
    u"{ \"holdDrag\": [[5, 6], [7, 8]] }, { \"wait\": 250 }"_s));
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("steps[11]"));
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("last step"));
}

TEST_F (FigureDefinitionTest, RefusesAHeldDragWithOnePosition)
{
  const auto figure = load (replaced (
    kCompleteDefinition, u"{ \"holdDrag\": [[5, 6], [7, 8]] }"_s,
    u"{ \"holdDrag\": [[5, 6]] }"_s));
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("holdDrag"));
  EXPECT_THAT (
    figure.error ().toStdString (),
    HasSubstr ("[x, y] for the start and [x, y] for the end"));
}

TEST_F (FigureDefinitionTest, RefusesAHeldDragOutsideTheWindow)
{
  const auto figure = load (replaced (
    kCompleteDefinition, u"{ \"holdDrag\": [[5, 6], [7, 8]] }"_s,
    u"{ \"holdDrag\": [[5, 6], [1000, 8]] }"_s));
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("holdDrag"));
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("1000x700"));
}

TEST_F (FigureDefinitionTest, RefusesAFileOutsideTheDirectoryOfTheFigures)
{
  files_.write (u"toolbar.js"_s, u"// script"_s);
  const auto file = files_.write (u"toolbar.json"_s, kCompleteDefinition);
  const DefinitionFiles other_root_files;
  const auto figure = load_figure_definition (file, other_root_files.root ());
  ASSERT_FALSE (figure);
  EXPECT_THAT (figure.error ().toStdString (), HasSubstr ("not below"));
}

TEST (FindFigureDefinitions, ReturnsTheJsonFilesInPathOrder)
{
  const DefinitionFiles files;
  files.write (u"b.json"_s, u"{}"_s);
  files.write (u"interface/a.json"_s, u"{}"_s);
  files.write (u"a.json"_s, u"{}"_s);
  files.write (u"interface/notes.txt"_s, u"notes"_s);
  files.write (u"interface/toolbar.js"_s, u"// script"_s);

  const auto found = find_figure_definitions (files.root ());
  ASSERT_TRUE (found) << found.error ().toStdString ();
  const auto names =
    *found | std::views::transform ([&] (const std::filesystem::path &file) {
      return utils::Utf8String::from_path (file.lexically_relative (files.root ()))
        .to_qstring ();
    })
    | std::ranges::to<QStringList> ();
  EXPECT_THAT (
    names, ElementsAre (u"a.json"_s, u"b.json"_s, u"interface/a.json"_s));
}

TEST (FindFigureDefinitions, RefusesADirectoryThatDoesNotExist)
{
  const auto directory = utils::io::make_tmp_dir ();
  const auto missing =
    utils::Utf8String::from_qstring (directory->path ()).to_path () / "missing";
  const auto found = find_figure_definitions (missing);
  ASSERT_FALSE (found);
  EXPECT_THAT (found.error ().toStdString (), HasSubstr ("missing"));
}

class ApplySettingsTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    directory_ = utils::io::make_tmp_dir ();
    auto directories = utils::UserDirectories::make_private (
      utils::Utf8String::from_qstring (directory_->path ()).to_path ());
    ASSERT_TRUE (directories) << directories.error ().view ();
    directories_ =
      std::make_unique<utils::UserDirectories> (std::move (*directories));
    settings_ = std::make_unique<utils::AppSettings> (
      std::make_unique<zrythm::test_helpers::InMemorySettingsBackend> (),
      *directories_);
  }

  zrythm::test_helpers::QtCacheVariables  qt_cache_variables_;
  std::unique_ptr<QTemporaryDir>          directory_;
  std::unique_ptr<utils::UserDirectories> directories_;
  std::unique_ptr<utils::AppSettings>     settings_;
};

TEST_F (ApplySettingsTest, WritesEverySettingOfTheFigure)
{
  const DefinitionFiles files;
  const auto            file = files.write (
    u"a.json"_s,
    uR"({ "settings": { "themeMode": "Light", "leftPanelVisible": false, "undoStackLength": 64 } })"_s);
  const auto figure = load_figure_definition (file, files.root ());
  ASSERT_TRUE (figure) << figure.error ().toStdString ();

  EXPECT_EQ (settings_->themeMode (), utils::AppSettings::ThemeMode::Dark);
  EXPECT_TRUE (settings_->leftPanelVisible ());
  EXPECT_EQ (settings_->undoStackLength (), 128);

  EXPECT_TRUE (apply_settings (*settings_, *figure));

  EXPECT_EQ (settings_->themeMode (), utils::AppSettings::ThemeMode::Light);
  EXPECT_FALSE (settings_->leftPanelVisible ());
  EXPECT_EQ (settings_->undoStackLength (), 64);
}

TEST_F (ApplySettingsTest, RefusesANameThatIsNoSetting)
{
  FigureDefinition figure;
  figure.settings.push_back (
    SettingValue{ .name = u"noSuchSetting"_s, .value = true });

  const auto applied = apply_settings (*settings_, figure);
  ASSERT_FALSE (applied);
  EXPECT_THAT (applied.error ().toStdString (), HasSubstr ("noSuchSetting"));
}

TEST_F (ApplySettingsTest, RefusesAPropertyOfTheBaseClass)
{
  FigureDefinition figure;
  figure.settings.push_back (
    SettingValue{ .name = u"objectName"_s, .value = u"x"_s });

  const auto applied = apply_settings (*settings_, figure);
  ASSERT_FALSE (applied);
  EXPECT_THAT (applied.error ().toStdString (), HasSubstr ("objectName"));
  EXPECT_EQ (settings_->objectName (), QString{});
}

/** @brief Adds an item with the object name @p name below @p window. */
QQuickItem *
add_item (QQuickWindow &window, const QString &name)
{
  auto * item = new QQuickItem;
  item->setParent (&window);
  item->setObjectName (name);
  return item;
}

class ApplyItemPropertiesTest : public ::testing::Test
{
protected:
  test_helpers::ScopedQGuiApplication app_;
  QQuickWindow                        window_;
};

TEST_F (ApplyItemPropertiesTest, WritesEveryPropertyOfTheFigure)
{
  auto * indicator = add_item (window_, u"dspLoadIndicator"_s);
  auto * editor = add_item (window_, u"editor"_s);
  editor->setVisible (true);

  FigureDefinition figure;
  figure.properties = {
    ItemProperty{
                 .object_name = u"dspLoadIndicator"_s, .name = u"opacity"_s, .value = 0.5   },
    ItemProperty{
                 .object_name = u"editor"_s,           .name = u"visible"_s, .value = false },
    ItemProperty{ .object_name = u"editor"_s,          .name = u"width"_s,   .value = 320   },
  };

  const auto applied = apply_item_properties (window_, figure);
  ASSERT_TRUE (applied) << applied.error ().toStdString ();
  EXPECT_DOUBLE_EQ (indicator->opacity (), 0.5);
  EXPECT_FALSE (editor->isVisible ());
  EXPECT_DOUBLE_EQ (editor->width (), 320.0);
}

TEST_F (ApplyItemPropertiesTest, WritesOnEveryItemWithTheObjectName)
{
  auto * first = add_item (window_, u"editor"_s);
  auto * second = add_item (window_, u"editor"_s);

  FigureDefinition figure;
  figure.properties.push_back (
    ItemProperty{ .object_name = u"editor"_s, .name = u"height"_s, .value = 24 });

  const auto applied = apply_item_properties (window_, figure);
  ASSERT_TRUE (applied) << applied.error ().toStdString ();
  EXPECT_DOUBLE_EQ (first->height (), 24.0);
  EXPECT_DOUBLE_EQ (second->height (), 24.0);
}

TEST_F (ApplyItemPropertiesTest, RefusesAnObjectNameThatNoItemHas)
{
  FigureDefinition figure;
  figure.properties.push_back (
    ItemProperty{ .object_name = u"missing"_s, .name = u"width"_s, .value = 3 });

  const auto applied = apply_item_properties (window_, figure);
  ASSERT_FALSE (applied);
  EXPECT_THAT (applied.error ().toStdString (), HasSubstr ("missing"));
}

TEST_F (ApplyItemPropertiesTest, RefusesAPropertyThatTheItemDoesNotHave)
{
  add_item (window_, u"editor"_s);
  FigureDefinition figure;
  figure.properties.push_back (
    ItemProperty{
      .object_name = u"editor"_s, .name = u"noSuchProperty"_s, .value = 3 });

  const auto applied = apply_item_properties (window_, figure);
  ASSERT_FALSE (applied);
  EXPECT_THAT (applied.error ().toStdString (), HasSubstr ("noSuchProperty"));
}

TEST_F (ApplyItemPropertiesTest, RefusesAPropertyThatCannotBeWritten)
{
  add_item (window_, u"editor"_s);
  FigureDefinition figure;
  figure.properties.push_back (
    ItemProperty{
      .object_name = u"editor"_s, .name = u"childrenRect"_s, .value = 3 });

  const auto applied = apply_item_properties (window_, figure);
  ASSERT_FALSE (applied);
  EXPECT_THAT (applied.error ().toStdString (), HasSubstr ("cannot be written"));
}

TEST_F (ApplyItemPropertiesTest, RefusesAValueThatThePropertyCannotHold)
{
  add_item (window_, u"editor"_s);
  FigureDefinition figure;
  figure.properties.push_back (
    ItemProperty{
      .object_name = u"editor"_s, .name = u"width"_s, .value = u"many"_s });

  const auto applied = apply_item_properties (window_, figure);
  ASSERT_FALSE (applied);
  EXPECT_THAT (applied.error ().toStdString (), HasSubstr ("was not set to"));
}

} // namespace
} // namespace zrythm::capture
