// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

namespace zrythm::frontends::gui
{

/**
 * @brief Sets up the fonts of the application from the bundled font
 * files.
 *
 * Adds every bundled font file to the font database, makes the main
 * bundled font the application font (the size of the current
 * application font is kept), and registers the bundled fonts as the
 * fallbacks of the scripts they cover: Arabic, Hebrew, Thai, Hangul,
 * Han (Simplified Chinese, Traditional Chinese, Korean), kana, and
 * the symbols that the main font lacks. The family names are the ones
 * under which the platform registers the files.
 *
 * The symbol fonts follow the fonts of every script, so symbols in
 * text of any script come from the bundled files.
 *
 * Every character that a bundled font has is drawn from the bundled
 * files. Characters that no bundled font has are drawn with a system
 * font.
 *
 * A QGuiApplication must exist.
 */
void
set_up_bundled_fonts ();

} // namespace zrythm::frontends::gui
