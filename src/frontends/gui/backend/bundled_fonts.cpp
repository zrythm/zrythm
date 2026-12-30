// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <array>
#include <cstddef>
#include <string_view>

#include "utils/format_qt.h"

#include "frontends/gui/backend/bundled_fonts.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

#include <QChar>
#include <QCoreApplication>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

namespace zrythm::frontends::gui
{

namespace
{

// The resource path of each bundled font file
constexpr std::string_view main_font =
  ":/qt/qml/Zrythm/fonts/NotoSans-VariableFont_wdth_wght.ttf";
constexpr std::string_view italic_font =
  ":/qt/qml/Zrythm/fonts/NotoSans-Italic-VariableFont_wdth_wght.ttf";
constexpr std::string_view arabic_font =
  ":/qt/qml/Zrythm/fonts/NotoSansArabic-VariableFont_wdth_wght.ttf";
constexpr std::string_view hebrew_font =
  ":/qt/qml/Zrythm/fonts/NotoSansHebrew-VariableFont_wdth_wght.ttf";
constexpr std::string_view thai_font =
  ":/qt/qml/Zrythm/fonts/NotoSansThai-VariableFont_wdth_wght.ttf";
constexpr std::string_view korean_font =
  ":/qt/qml/Zrythm/fonts/NotoSansKR-VariableFont_wght.ttf";
constexpr std::string_view han_simplified_font =
  ":/qt/qml/Zrythm/fonts/NotoSansSC-VariableFont_wght.ttf";
constexpr std::string_view han_traditional_font =
  ":/qt/qml/Zrythm/fonts/NotoSansTC-VariableFont_wght.ttf";
constexpr std::string_view symbols_font =
  ":/qt/qml/Zrythm/fonts/NotoSansSymbols-VariableFont_wght.ttf";
constexpr std::string_view symbols2_font =
  ":/qt/qml/Zrythm/fonts/NotoSansSymbols2-Regular.ttf";

// Every bundled font file
constexpr std::array all_fonts{
  main_font,    italic_font,   arabic_font,         hebrew_font,
  thai_font,    korean_font,   han_simplified_font, han_traditional_font,
  symbols_font, symbols2_font,
};

// The maximum number of fallback fonts for a script
constexpr std::size_t max_fallback_fonts = 3;

/**
 * @brief The fonts tried for the characters of a script that the main
 * font does not have, first to last. An empty path ends the list.
 */
struct ScriptFallbacks
{
  QChar::Script                                    script{};
  std::array<std::string_view, max_fallback_fonts> fonts;
};

constexpr std::array script_fallbacks{
  ScriptFallbacks{
                  .script = QChar::Script_Arabic,
                  .fonts = { arabic_font },
                  },
  ScriptFallbacks{
                  .script = QChar::Script_Hebrew,
                  .fonts = { hebrew_font },
                  },
  ScriptFallbacks{
                  .script = QChar::Script_Thai,
                  .fonts = { thai_font },
                  },
  ScriptFallbacks{
                  .script = QChar::Script_Hangul,
                  .fonts = { korean_font },
                  },
  ScriptFallbacks{
                  .script = QChar::Script_Han,
                  .fonts = { han_simplified_font, han_traditional_font, korean_font },
                  },
  // The kana are in every Han file
  ScriptFallbacks{
                  .script = QChar::Script_Hiragana,
                  .fonts = { han_simplified_font },
                  },
  ScriptFallbacks{
                  .script = QChar::Script_Katakana,
                  .fonts = { han_simplified_font },
                  },
  // Qt also takes the fallbacks of Script_Common for Latin characters
  // and symbols
  ScriptFallbacks{
                  .script = QChar::Script_Common,
                  .fonts = { symbols_font, symbols2_font },
                  },
};

QString
to_qstring (std::string_view path)
{
  return utils::Utf8String::from_utf8_encoded_string (path).to_qstring ();
}

} // namespace

void
set_up_bundled_fonts ()
{
  z_return_if_fail (
    qobject_cast<QGuiApplication *> (QCoreApplication::instance ()) != nullptr);

  // The family of each bundled font file, as the platform registered
  // it
  QHash<QString, QString> family_by_path;
  QStringList             main_font_families;
  for (const auto path : all_fonts)
    {
      const QString path_string = to_qstring (path);
      const int     font_id = QFontDatabase::addApplicationFont (path_string);
      if (font_id < 0)
        {
          z_warning ("failed to load the bundled font file {}", path);
          continue;
        }
      const QStringList families =
        QFontDatabase::applicationFontFamilies (font_id);
      family_by_path.insert (path_string, families.value (0));
      z_debug (
        "loaded the bundled font file {} as the family {}", path_string,
        families);
      if (path == main_font)
        {
          main_font_families = families;
        }
    }

  QFont application_font = QGuiApplication::font ();
  if (main_font_families.isEmpty ())
    {
      z_warning (
        "the main bundled font is not available; the application font stays {}",
        application_font.families ());
    }
  else
    {
      application_font.setFamilies (main_font_families);
      QGuiApplication::setFont (application_font);
    }

  for (const auto &fallback : script_fallbacks)
    {
      QStringList fallback_families;
      for (const auto path : fallback.fonts)
        {
          if (path.empty ())
            {
              break;
            }
          const QString family = family_by_path.value (to_qstring (path));
          if (!family.isEmpty ())
            {
              fallback_families << family;
            }
        }
      QFontDatabase::setApplicationFallbackFontFamilies (
        fallback.script, fallback_families);
    }
}

} // namespace zrythm::frontends::gui
