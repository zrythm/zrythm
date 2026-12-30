<!-- SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org> -->
<!-- SPDX-License-Identifier: LicenseRef-ZrythmLicense -->

# Bundled fonts

The font files in this directory are resources of the executable. The
application loads all of them at startup (`set_up_bundled_fonts()` in
`src/frontends/gui/backend/bundled_fonts.h`) and takes the family names
from the files as the platform registers them.

Each file has a Zrythm-only family name: "Zrythm Sans", "Zrythm Sans
Arabic", "Zrythm Sans Hebrew", "Zrythm Sans Thai", "Zrythm Sans KR",
"Zrythm Sans SC", "Zrythm Sans TC", "Zrythm Sans Symbols" and "Zrythm
Sans Symbols 2". Zrythm draws text with these files. A system font has
no family in common with them. Characters that none of the files has,
for example emoji, come from a system font.

## Replacing a font file

Copy the new upstream Noto Sans file over the old one and keep the file
name: the resource paths in `bundled_fonts.cpp` contain the file names.
Then run from the repository root:

    python3 tools/rename_bundled_fonts.py

The script changes the family name and PostScript name records of each
file. Its test is `tools/tests/test_rename_bundled_fonts.py`.

## License

The fonts are under the SIL Open Font License 1.1. The license text of
each font is next to the font file (`OFL.txt`). The KR, SC and TC fonts
reserve the font name "Source"; no bundled family name contains it.
