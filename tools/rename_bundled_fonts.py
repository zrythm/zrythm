#!/usr/bin/env python3
# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

"""Rename the families of the bundled fonts to Zrythm-only names.

Each bundled font file keeps its glyphs, metrics, variations and
license records. Its family names change, so that no system font of
the user has the same family as a bundled font. Qt then takes the
UI text from the bundled files on every platform.

The fonts are licensed under the SIL Open Font License 1.1. The new
family names contain none of the reserved font names of the
copyright holders, and the license texts stay next to the files.

Run from the repository root after a font file is replaced:

    python3 tools/rename_bundled_fonts.py

The script stops with an error when a name record of a file keeps
the old family name, which means that its style is not one of
INSTANCE_STYLES.
"""

import sys
from pathlib import Path

# The name records that hold a family name: family, full name and
# typographic family.
FAMILY_NAME_IDS = frozenset({1, 4, 16})

# The name records that hold a PostScript name: the PostScript name of
# the face and the PostScript name of the variations of the file.
POSTSCRIPT_NAME_IDS = frozenset({6, 25})

RENAMED_NAME_IDS = FAMILY_NAME_IDS | POSTSCRIPT_NAME_IDS

FONTS_DIRECTORY = Path(__file__).resolve().parent.parent / (
    "src/frontends/gui/resources/fonts")

NEW_FAMILY = "Zrythm Sans"
NEW_POSTSCRIPT_FAMILY = "ZrythmSans"

# The styles of the named instances of the bundled fonts, as they stand
# after the family in a family record: "Thin" in "Noto Sans KR Thin",
# or "Thin Italic" in "Noto Sans Thin Italic".
INSTANCE_STYLES = frozenset({
    "Thin", "ExtraLight", "Light", "Regular", "Medium", "SemiBold",
    "Bold", "ExtraBold", "Black", "ExtraCondensed", "Condensed",
    "SemiCondensed", "Normal", "Italic",
}) | frozenset(
    style + " Italic" for style in (
        "Thin", "ExtraLight", "Light", "Medium", "SemiBold", "ExtraBold",
        "Black"))

# The same styles in a PostScript name, which has no spaces:
# "ThinItalic" in "NotoSans-ThinItalic".
POSTSCRIPT_INSTANCE_STYLES = frozenset(
    style.replace(" ", "") for style in INSTANCE_STYLES)

# The bundled fonts: the path of each file from FONTS_DIRECTORY, the
# part of its family after "Noto Sans", and the part after "NotoSans"
# in its PostScript name.
BUNDLED_FONT_SUFFIXES = {
    "NotoSans/NotoSans-VariableFont_wdth_wght.ttf": ("", ""),
    "NotoSans/NotoSans-Italic-VariableFont_wdth_wght.ttf": ("", ""),
    "Noto_Sans_Arabic/NotoSansArabic-VariableFont_wdth_wght.ttf": (
        " Arabic", "Arabic"),
    "Noto_Sans_Hebrew/NotoSansHebrew-VariableFont_wdth_wght.ttf": (
        " Hebrew", "Hebrew"),
    "Noto_Sans_Thai/NotoSansThai-VariableFont_wdth_wght.ttf": (
        " Thai", "Thai"),
    "Noto_Sans_KR/NotoSansKR-VariableFont_wght.ttf": (" KR", "KR"),
    "Noto_Sans_SC/NotoSansSC-VariableFont_wght.ttf": (" SC", "SC"),
    "Noto_Sans_TC/NotoSansTC-VariableFont_wght.ttf": (" TC", "TC"),
    "Noto_Sans_Symbols/NotoSansSymbols-VariableFont_wght.ttf": (
        " Symbols", "Symbols"),
    "Noto_Sans_Symbols_2/NotoSansSymbols2-Regular.ttf": (
        " Symbols 2", "Symbols2"),
}

# The rename of each bundled font, as the arguments of rename_families()
# with the path of the file added.
BUNDLED_FONTS = [
    {
        "path": FONTS_DIRECTORY / path,
        "family": "Noto Sans" + family_suffix,
        "postscript_family": "NotoSans" + postscript_suffix,
        "new_family": NEW_FAMILY + family_suffix,
        "new_postscript_family": NEW_POSTSCRIPT_FAMILY + postscript_suffix,
    }
    for path, (family_suffix, postscript_suffix)
    in BUNDLED_FONT_SUFFIXES.items()
]


def replace_family(text, family, new_family, separator, styles):
    """Return `text` with `family` replaced by `new_family`.

    A family matches the whole text, or the part of the text before
    `separator` when the part after it is one of `styles`.
    """
    if text == family:
        return new_family
    prefix = family + separator
    if text.startswith(prefix):
        style = text[len(prefix):]
        if style in styles:
            return new_family + separator + style
    return text


def renamed_name_text(name_id, text, family, postscript_family,
                      new_family, new_postscript_family):
    """Return the new text of the name record `name_id` that holds
    `text`.

    A family record gets the new family in place of the old one, and
    a PostScript record the new PostScript family. Every other record
    keeps its text.
    """
    if name_id in FAMILY_NAME_IDS:
        return replace_family(
            text, family, new_family, " ", INSTANCE_STYLES)
    if name_id in POSTSCRIPT_NAME_IDS:
        return replace_family(
            text, postscript_family, new_postscript_family, "-",
            POSTSCRIPT_INSTANCE_STYLES)
    return text


def renamed_name_records(names, family, postscript_family, new_family,
                         new_postscript_family):
    """Return the name records of a font with the new family names.

    `names` maps a name ID to its text. Returns the same mapping with
    the text of each record renamed (see renamed_name_text).
    """
    return {
        name_id: renamed_name_text(
            name_id, text, family, postscript_family, new_family,
            new_postscript_family)
        for name_id, text in names.items()}


def rename_families(path, family, postscript_family, new_family,
                    new_postscript_family):
    """Rename the families of the font file at `path`, in place.

    Each name record is renamed from its own text, so that records of
    one name ID in different languages keep their text. Raise
    ValueError, and leave the file as it is, when a family record or
    a PostScript record keeps the old family after the rename: its
    style is not one of the known styles.

    Return whether the file changed.
    """
    from fontTools.ttLib import TTFont

    font = TTFont(path)
    changed = False
    for record in font["name"].names:
        old_text = record.toUnicode()
        new_text = renamed_name_text(
            record.nameID, old_text, family, postscript_family,
            new_family, new_postscript_family)
        if record.nameID in FAMILY_NAME_IDS:
            old_prefix = family + " "
        elif record.nameID in POSTSCRIPT_NAME_IDS:
            old_prefix = postscript_family + "-"
        else:
            continue
        if new_text.startswith(old_prefix):
            raise ValueError(
                f"{path}: the name record {record.nameID} "
                f"{old_text!r} has an unknown style")
        if new_text != old_text:
            record.string = new_text
            changed = True
    if changed:
        font.save(path)
    return changed


def main():
    """Rename every bundled font. Return the exit code."""
    try:
        import fontTools  # noqa: F401
    except ImportError as error:
        print(f"error: this script needs fonttools: {error}", file=sys.stderr)
        return 1
    changed = 0
    for entry in BUNDLED_FONTS:
        arguments = {key: value for key, value in entry.items() if key != "path"}
        try:
            if rename_families(entry["path"], **arguments):
                changed += 1
        except ValueError as error:
            print(f"error: {error}", file=sys.stderr)
            return 1
    print(f"renamed {changed} of {len(BUNDLED_FONTS)} bundled font files")
    return 0


if __name__ == "__main__":
    sys.exit(main())
