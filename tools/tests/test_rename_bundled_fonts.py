# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

import sys
from pathlib import Path

import pytest

pytest.importorskip("fontTools")

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from rename_bundled_fonts import (
    BUNDLED_FONTS,
    RENAMED_NAME_IDS,
    rename_families,
    renamed_name_records,
)


def make_font(directory, names, with_fvar=False, mac=True):
    """Write a font whose name table holds `names` and return its path.

    A Macintosh record is added for each name when `mac` is true.
    """
    builder = FontBuilder(100, isTTF=True)
    builder.setupGlyphOrder([".notdef", "A"])
    builder.setupCharacterMap({0x41: "A"})
    advance = 50
    pen = TTGlyphPen(None)
    pen.moveTo((0, 0))
    pen.lineTo((0, 700))
    pen.lineTo((advance, 700))
    pen.lineTo((advance, 0))
    pen.closePath()
    glyph = pen.glyph()
    builder.setupGlyf({".notdef": glyph, "A": glyph})
    builder.setupHorizontalMetrics(
        {".notdef": (advance, 0), "A": (advance, 0)})
    builder.setupHorizontalHeader(ascent=80, descent=-20)
    builder.setupNameTable(names, mac=mac)
    builder.setupOS2()
    builder.setupPost()
    if with_fvar:
        builder.setupFvar(
            [("wght", 100, 400, 900, "Weight")],
            [{"location": {"wght": 500}, "stylename": "Medium"}])
    path = directory / "Font.ttf"
    builder.font.save(path)
    return path


def sample_names():
    """The name records of a script font at its default instance."""
    return {
        0: "Copyright 2014-2021 Adobe, with Reserved Font Name 'Source'.",
        1: "Noto Sans KR Thin",
        2: "Regular",
        3: "2.004;ADBO;NotoSansKR-Thin;ADOBE",
        4: "Noto Sans KR Thin",
        5: "Version 2.004",
        6: "NotoSansKR-Thin",
        7: "Source is a trademark of Adobe",
        13: "This Font Software is licensed under the SIL Open Font License",
        16: "Noto Sans KR",
        17: "Thin",
        25: "NotoSansKR",
        256: "Weight",
        266: "Thin",
        270: "Medium",
    }


def name_map(font):
    return {record.nameID: record.toUnicode() for record in font["name"].names}


def test_renamed_name_ids_are_the_family_records():
    assert RENAMED_NAME_IDS == frozenset({1, 4, 6, 16, 25})


def test_renamed_records_follow_the_new_family_and_its_postscript_name():
    records = renamed_name_records(
        sample_names(), family="Noto Sans KR", postscript_family="NotoSansKR",
        new_family="Zrythm Sans KR", new_postscript_family="ZrythmSansKR")
    assert records == {
        **sample_names(),
        1: "Zrythm Sans KR Thin",
        4: "Zrythm Sans KR Thin",
        6: "ZrythmSansKR-Thin",
        16: "Zrythm Sans KR",
        25: "ZrythmSansKR",
    }


def test_records_without_the_old_family_stay_unchanged():
    names = {1: "Other Sans", 6: "OtherSans-Regular", 16: "Other Sans"}
    assert renamed_name_records(
        names, family="Noto Sans", postscript_family="NotoSans",
        new_family="Zrythm Sans", new_postscript_family="ZrythmSans") == names


def test_the_default_instance_suffix_is_kept():
    names = {1: "Noto Sans Hebrew Thin", 4: "Noto Sans Hebrew Thin",
             6: "NotoSansHebrew-Thin", 16: "Noto Sans Hebrew"}
    records = renamed_name_records(
        names, family="Noto Sans Hebrew", postscript_family="NotoSansHebrew",
        new_family="Zrythm Sans Hebrew", new_postscript_family="ZrythmSansHebrew")
    assert records[1] == "Zrythm Sans Hebrew Thin"
    assert records[4] == "Zrythm Sans Hebrew Thin"
    assert records[6] == "ZrythmSansHebrew-Thin"
    assert records[16] == "Zrythm Sans Hebrew"


def test_an_instance_style_of_two_words_is_renamed():
    names = {1: "Noto Sans Thin Italic", 4: "Noto Sans Thin Italic",
             6: "NotoSans-ThinItalic", 16: "Noto Sans"}
    records = renamed_name_records(
        names, family="Noto Sans", postscript_family="NotoSans",
        new_family="Zrythm Sans", new_postscript_family="ZrythmSans")
    assert records == {1: "Zrythm Sans Thin Italic",
                       4: "Zrythm Sans Thin Italic",
                       6: "ZrythmSans-ThinItalic",
                       16: "Zrythm Sans"}


def test_a_record_that_only_starts_like_the_family_is_unchanged():
    names = {1: "Noto Sans Symbols 2"}
    assert renamed_name_records(
        names, family="Noto Sans Symbols", postscript_family="NotoSansSymbols",
        new_family="Zrythm Sans Symbols", new_postscript_family="ZrythmSansSymbols"
    ) == names


def test_the_postscript_name_needs_the_family_then_a_separator():
    names = {6: "NotoSansSymbols2-Regular", 25: "NotoSansSymbolsExtra",
             314: "NotoSansSymbols-Medium"}
    assert renamed_name_records(
        names, family="Noto Sans Symbols", postscript_family="NotoSansSymbols",
        new_family="Zrythm Sans Symbols", new_postscript_family="ZrythmSansSymbols"
    ) == names
    names = {6: "NotoSansSymbols-Regular", 25: "NotoSansSymbols"}
    assert renamed_name_records(
        names, family="Noto Sans Symbols", postscript_family="NotoSansSymbols",
        new_family="Zrythm Sans Symbols", new_postscript_family="ZrythmSansSymbols"
    ) == {6: "ZrythmSansSymbols-Regular", 25: "ZrythmSansSymbols"}


def test_rename_families_rewrites_the_file(tmp_path):
    path = make_font(tmp_path, sample_names())
    rename_families(
        path, family="Noto Sans KR", postscript_family="NotoSansKR",
        new_family="Zrythm Sans KR", new_postscript_family="ZrythmSansKR")
    names = name_map(TTFont(path))
    assert names[1] == "Zrythm Sans KR Thin"
    assert names[16] == "Zrythm Sans KR"
    assert names[25] == "ZrythmSansKR"
    assert names[0] == sample_names()[0]
    assert names[7] == sample_names()[7]


def test_rename_families_keeps_the_rest_of_the_font(tmp_path):
    path = make_font(tmp_path, sample_names(), with_fvar=True)
    before = TTFont(path)
    rename_families(
        path, family="Noto Sans KR", postscript_family="NotoSansKR",
        new_family="Zrythm Sans KR", new_postscript_family="ZrythmSansKR")
    after = TTFont(path)
    assert [a.axisTag for a in after["fvar"].axes] == ["wght"]
    assert after["fvar"].instances[0].coordinates["wght"] == 500
    assert after["hmtx"]["A"] == before["hmtx"]["A"]


def test_rename_families_renames_each_record_from_its_own_text(tmp_path):
    names = sample_names()
    # The family name in two languages
    names[1] = {"en": "Noto Sans KR Thin", "ko": "노토 산스 KR Thin"}
    path = make_font(tmp_path, names, mac=False)
    rename_families(
        path, family="Noto Sans KR", postscript_family="NotoSansKR",
        new_family="Zrythm Sans KR", new_postscript_family="ZrythmSansKR")
    texts = {record.toUnicode() for record in TTFont(path)["name"].names
             if record.nameID == 1}
    assert texts == {"Zrythm Sans KR Thin", "노토 산스 KR Thin"}


def test_rename_families_rejects_a_record_with_an_unknown_style(tmp_path):
    names = {**sample_names(), 1: "Noto Sans KR Fancy"}
    path = make_font(tmp_path, names)
    with pytest.raises(ValueError, match="unknown style"):
        rename_families(
            path, family="Noto Sans KR", postscript_family="NotoSansKR",
            new_family="Zrythm Sans KR", new_postscript_family="ZrythmSansKR")
    assert name_map(TTFont(path)) == names


def test_each_bundled_font_gets_its_own_family():
    families = [entry["new_family"] for entry in BUNDLED_FONTS]
    assert len(families) == len(set(families)) + 1
    assert families.count("Zrythm Sans") == 2
    assert "Zrythm Sans KR" in families
    assert "Zrythm Sans Symbols 2" in families
    assert not any("Source" in family for family in families)
    assert not any("Noto" in family for family in families)
