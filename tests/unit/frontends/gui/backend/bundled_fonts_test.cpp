// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>
#include <vector>

#include "frontends/gui/backend/bundled_fonts.h"

#include <QChar>
#include <QFont>
#include <QFontDatabase>
#include <QFontInfo>
#include <QFontMetricsF>
#include <QGlyphRun>
#include <QGuiApplication>
#include <QList>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QTextLayout>

#include "helpers/scoped_qguiapplication.h"

#include <gtest/gtest.h>

using namespace Qt::StringLiterals;
using namespace std::literals::string_view_literals;

namespace zrythm::frontends::gui
{

namespace
{

// The scripts whose application fallback lists the setup changes
constexpr auto scripts = std::views::iota (
  static_cast<int> (QChar::Script_Common),
  static_cast<int> (QChar::ScriptCount));

// The styles that a platform can add to the family name of a file
// whose default instance is not the regular one
constexpr std::array style_suffixes{
  u" Thin"_sv,    u" ExtraLight"_sv, u" Light"_sv,
  u" Regular"_sv, u" Medium"_sv,     u" SemiBold"_sv,
  u" Bold"_sv,    u" ExtraBold"_sv,  u" Black"_sv,
};

// A family matches an expected name when it is that name, or that
// name with a style suffix.
bool
family_matches (const QString &family, const QString &expected)
{
  return family == expected
         || std::ranges::any_of (style_suffixes, [&] (std::u16string_view suffix) {
              return family == expected + QStringView (suffix);
            });
}

// The family of the font that draws @p character with the application
// font. The font has no glyph for the character when the result is
// empty.
std::optional<QString>
family_of_character (char16_t character)
{
  QTextLayout layout (QString (QChar (character)), QGuiApplication::font ());
  layout.beginLayout ();
  layout.createLine ();
  layout.endLayout ();
  const QList<QGlyphRun> runs = layout.glyphRuns ();
  if (runs.isEmpty () || runs.first ().glyphIndexes ().isEmpty ())
    return std::nullopt;
  // The glyph index 0 is the missing glyph of a font
  if (runs.first ().glyphIndexes ().first () == 0)
    return std::nullopt;
  return runs.first ().rawFont ().familyName ();
}

struct FallbackList
{
  QChar::Script script{};
  QStringList   families;
};

struct ScriptCharacter
{
  char16_t character;
  QString  family;
};

} // namespace

class BundledFontsTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    app_ = std::make_unique<test_helpers::ScopedQGuiApplication> ();
    for (const auto script_value : scripts)
      {
        const auto script = static_cast<QChar::Script> (script_value);
        fallbacks_before_.emplace_back (
          script, QFontDatabase::applicationFallbackFontFamilies (script));
      }
    set_up_bundled_fonts ();
  }

  // The fallback lists stay after the application ends, so they are
  // put back here. The application fonts end with the QGuiApplication.
  void TearDown () override
  {
    for (const auto &[script, fallbacks] : fallbacks_before_)
      {
        QFontDatabase::setApplicationFallbackFontFamilies (script, fallbacks);
      }
    app_.reset ();
  }

  std::unique_ptr<test_helpers::ScopedQGuiApplication> app_;

private:
  // The fallback families of each script before the bundled fonts were
  // set up
  std::vector<std::pair<QChar::Script, QStringList>> fallbacks_before_;
};

// A request for the main family resolves to the bundled font, and the
// application font is that family.
TEST_F (BundledFontsTest, MainFamilyIsTheApplicationFont)
{
  EXPECT_EQ (QFontInfo (QFont (u"Zrythm Sans"_s)).family (), u"Zrythm Sans"_s);
  const QStringList application_families = QGuiApplication::font ().families ();
  ASSERT_FALSE (application_families.isEmpty ());
  EXPECT_EQ (application_families.constFirst (), u"Zrythm Sans"_s);
}

TEST_F (BundledFontsTest, EveryBundledFamilyIsRegistered)
{
  const QStringList expected{
    u"Zrythm Sans"_s,      u"Zrythm Sans Arabic"_s,  u"Zrythm Sans Hebrew"_s,
    u"Zrythm Sans Thai"_s, u"Zrythm Sans KR"_s,      u"Zrythm Sans SC"_s,
    u"Zrythm Sans TC"_s,   u"Zrythm Sans Symbols"_s, u"Zrythm Sans Symbols 2"_s,
  };
  const QStringList registered = QFontDatabase::families ();
  for (const auto &expected_family : expected)
    {
      EXPECT_TRUE (
        std::ranges::any_of (
          registered,
          [&] (const auto &candidate) {
            return family_matches (candidate, expected_family);
          }))
        << expected_family.toStdString ();
    }
}

// Every script falls back to the bundled symbol fonts, after the fonts
// of its own script when it has one, and every fallback is a registered
// family.
TEST_F (BundledFontsTest, FallbackListsFollowTheScriptTable)
{
  const std::array lists{
    FallbackList{
                 .script = QChar::Script_Arabic,   .families = { u"Zrythm Sans Arabic"_s }     },
    FallbackList{
                 .script = QChar::Script_Hebrew,   .families = { u"Zrythm Sans Hebrew"_s }     },
    FallbackList{
                 .script = QChar::Script_Thai,     .families = { u"Zrythm Sans Thai"_s }       },
    FallbackList{
                 .script = QChar::Script_Hangul,   .families = { u"Zrythm Sans KR"_s }         },
    FallbackList{
                 .script = QChar::Script_Han,
                 .families = { u"Zrythm Sans SC"_s, u"Zrythm Sans TC"_s, u"Zrythm Sans KR"_s } },
    FallbackList{
                 .script = QChar::Script_Hiragana, .families = { u"Zrythm Sans SC"_s }         },
    FallbackList{
                 .script = QChar::Script_Katakana, .families = { u"Zrythm Sans SC"_s }         },
  };
  const QStringList symbol_families{
    u"Zrythm Sans Symbols"_s,
    u"Zrythm Sans Symbols 2"_s,
  };
  const QStringList registered = QFontDatabase::families ();
  for (const auto script_value : scripts)
    {
      const auto  script = static_cast<QChar::Script> (script_value);
      QStringList expected_families;
      const auto  script_list =
        std::ranges::find (lists, script, &FallbackList::script);
      if (script_list != lists.end ())
        {
          expected_families = script_list->families;
        }
      expected_families << symbol_families;

      const QStringList fallbacks =
        QFontDatabase::applicationFallbackFontFamilies (script);
      ASSERT_EQ (fallbacks.size (), expected_families.size ()) << script;
      for (
        const auto &[fallback, expected] :
        std::views::zip (fallbacks, expected_families))
        {
          EXPECT_TRUE (family_matches (fallback, expected))
            << fallback.toStdString ();
          EXPECT_TRUE (registered.contains (fallback))
            << fallback.toStdString ();
        }
    }
}

// A character of each script that the main font lacks is drawn with
// the bundled font of its script.
TEST_F (BundledFontsTest, TextOfEachScriptIsDrawnWithItsBundledFont)
{
  const std::array characters{
    ScriptCharacter{ .character = u'ع',  .family = u"Zrythm Sans Arabic"_s    },
    ScriptCharacter{ .character = u'א',  .family = u"Zrythm Sans Hebrew"_s    },
    ScriptCharacter{ .character = u'ก',  .family = u"Zrythm Sans Thai"_s      },
    ScriptCharacter{ .character = u'한', .family = u"Zrythm Sans KR"_s        },
    // Han: Simplified Chinese first
    ScriptCharacter{ .character = u'漢', .family = u"Zrythm Sans SC"_s        },
    // The kana are in the Simplified Chinese file
    ScriptCharacter{ .character = u'あ', .family = u"Zrythm Sans SC"_s        },
    ScriptCharacter{ .character = u'ア', .family = u"Zrythm Sans SC"_s        },
    // The note is in the first symbols file, the star only in the
    // second one
    ScriptCharacter{ .character = u'♪',  .family = u"Zrythm Sans Symbols"_s   },
    ScriptCharacter{ .character = u'★',  .family = u"Zrythm Sans Symbols 2"_s },
  };
  for (const auto &row : characters)
    {
      SCOPED_TRACE (QString::number (row.character, 16).toStdString ());
      const auto family = family_of_character (row.character);
      ASSERT_TRUE (family.has_value ());
      EXPECT_TRUE (family_matches (*family, row.family))
        << family->toStdString ();
    }
}

// The weights of the main family give the glyphs of the bundled
// variable font, which differ in width.
TEST_F (BundledFontsTest, WeightsOfTheMainFamilyDifferInWidth)
{
  QFont normal (u"Zrythm Sans"_s);
  normal.setPixelSize (100);
  QFont medium (u"Zrythm Sans"_s);
  medium.setPixelSize (100);
  medium.setWeight (QFont::Medium);
  EXPECT_NE (
    QFontMetricsF (normal).horizontalAdvance (u"nnnnnn"_s),
    QFontMetricsF (medium).horizontalAdvance (u"nnnnnn"_s));
}

} // namespace zrythm::frontends::gui
