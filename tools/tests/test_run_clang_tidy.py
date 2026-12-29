# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

import json
import os
import shlex
import stat
import subprocess
import sys
from pathlib import Path

import pytest
import yaml

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

import run_clang_tidy
from run_clang_tidy import (
    Check,
    CheckError,
    changed_sources,
    check,
    code_generating_targets,
    compiled_sources,
    generate_code,
    header_checks,
    include_directories,
    includes_file,
    main,
    merge_fixes,
    project_compile_commands,
    without_pch_load,
    write_compile_commands,
)

NO_SUCH_REVISION = "0" * 40


@pytest.fixture
def project(tmp_path, monkeypatch):
    """Return the root and the build directory of an empty project."""
    root = (tmp_path / "project").resolve()
    build_dir = root / "conanbuild" / "Debug"
    build_dir.mkdir(parents=True)
    (root / ".clang-tidy").write_text("---\nWarningsAsErrors: >\n  check-a,\n  check-b\n")
    monkeypatch.setattr(run_clang_tidy, "ROOT", root)
    return root, build_dir


@pytest.fixture
def fake_bin(tmp_path, monkeypatch):
    """Return a directory on PATH for programs that stand in for the real ones."""
    directory = tmp_path / "bin"
    directory.mkdir()
    monkeypatch.setenv("PATH", f"{directory}{os.pathsep}{os.environ['PATH']}")
    return directory


def write_database(build_dir, entries):
    """Write a compile database; each entry is (path, extra command text)."""
    database = [
        {
            "directory": str(path.parent),
            "file": str(path),
            "command": f"c++ -c {path} {extra}",
            "output": "",
        }
        for path, extra in entries
    ]
    (build_dir / "compile_commands.json").write_text(json.dumps(database))


def write_fake_program(directory, name, body):
    """Write an executable shell script named `name` into directory."""
    program = directory / name
    program.write_text(f"#!/bin/sh\n{body}")
    program.chmod(program.stat().st_mode | stat.S_IXUSR)
    return program


def write_fix_file(path, fixes):
    """Write a fix file as clang-tidy exports it.

    fixes is a list of (file, text); each replaces the first byte of file.
    """
    path.write_text(
        yaml.safe_dump(
            {
                "MainSourceFile": "/project/src/a.cpp",
                "Diagnostics": [
                    {
                        "DiagnosticName": f"check-{index}",
                        "DiagnosticMessage": {
                            "Message": "fix",
                            "FilePath": str(target),
                            "FileOffset": 0,
                            "Replacements": [
                                {
                                    "FilePath": str(target),
                                    "Offset": 0,
                                    "Length": 1,
                                    "ReplacementText": text,
                                }
                            ],
                        },
                    }
                    for index, (target, text) in enumerate(fixes)
                ],
            }
        )
    )


def write_fix_tools(fake_bin, tmp_path, monkeypatch, fix_file):
    """Write cmake, clang-tidy and clang-format as a --fix run uses them.

    clang-tidy appends its arguments to a record per source and copies
    fix_file to the file that --export-fixes names. Return the directory
    of the records and the record of the arguments of clang-format.
    """
    records = tmp_path / "records"
    records.mkdir()
    format_record = tmp_path / "format"
    monkeypatch.setenv("RECORDS", str(records))
    monkeypatch.setenv("FIXFILE", str(fix_file))
    monkeypatch.setenv("FORMAT", str(format_record))
    write_fake_program(fake_bin, "cmake", "")
    write_fake_program(
        fake_bin,
        "clang-tidy",
        'last=""\n'
        'for arg in "$@"; do last="$arg"; done\n'
        'printf "%s\\n" "$*" >> "$RECORDS/$(basename "$last")"\n'
        'printf ". %s\\n" "$HEADER" >&2\n'
        'while [ "$#" -gt 0 ]; do\n'
        'if [ "$1" = "--export-fixes" ]; then\n'
        'cp "$FIXFILE" "$2"\n'
        "shift\n"
        "fi\n"
        "shift\n"
        "done\n",
    )
    write_fake_program(
        fake_bin, "clang-format", 'printf "%s\\n" "$*" > "$FORMAT"\n'
    )
    return records, format_record


def git(repo, *args):
    subprocess.run(
        [
            "git",
            "-C",
            str(repo),
            "-c",
            "user.name=test",
            "-c",
            "user.email=test@example.com",
            "-c",
            "commit.gpgsign=false",
            *args,
        ],
        check=True,
        capture_output=True,
    )


def test_compiled_sources_lists_each_project_source_once(project):
    root, build_dir = project
    generated = build_dir / "src" / "utils" / "x_autogen" / "moc_x.cpp"
    write_database(
        build_dir,
        [
            (root / "src" / "a.cpp", ""),
            (root / "src" / "a.cpp", "-DOTHER_TARGET"),
            (root / "tests" / "t.cpp", ""),
            (root / "ext" / "soxr" / "e.cpp", ""),
            (root / "utils" / "u.cpp", ""),
            (root / "src" / "a.h", ""),
            (generated, ""),
        ],
    )

    assert compiled_sources(build_dir) == [root / "src" / "a.cpp", root / "tests" / "t.cpp"]


def test_compiled_sources_resolves_paths_relative_to_the_build_directory(project):
    root, build_dir = project
    tests = root / "tests"
    tests.mkdir()
    (build_dir / "compile_commands.json").write_text(
        json.dumps([{"directory": str(tests), "file": "t.cpp", "command": "c++ -c t.cpp"}])
    )

    assert compiled_sources(build_dir) == [tests / "t.cpp"]


def test_compiled_sources_rejects_a_unity_build(project):
    _, build_dir = project
    unity = build_dir / "src" / "CMakeFiles" / "zrythm_utils_lib.dir" / "Unity" / "unity_0_cxx.cxx"
    write_database(build_dir, [(unity, "")])

    with pytest.raises(CheckError, match="unity build"):
        compiled_sources(build_dir)


def test_compiled_sources_requires_a_configured_build_directory(project):
    _, build_dir = project

    with pytest.raises(CheckError, match="Configure the build directory"):
        compiled_sources(build_dir)


def test_compiled_sources_requires_project_sources(project):
    root, build_dir = project
    write_database(build_dir, [(root / "ext" / "soxr" / "e.cpp", "")])

    with pytest.raises(CheckError, match="lists no C or C\\+\\+ source"):
        compiled_sources(build_dir)


def test_changed_sources_covers_committed_and_uncommitted_changes(tmp_path, monkeypatch):
    repo = (tmp_path / "repo").resolve()
    repo.mkdir()
    (repo / "src").mkdir()
    git(repo, "init", "-q")
    monkeypatch.setattr(run_clang_tidy, "ROOT", repo)
    for name in ("a.cpp", "b.cpp", "c.cpp"):
        (repo / "src" / name).write_text("base\n")
    git(repo, "add", "-A")
    git(repo, "commit", "-q", "-m", "base")
    base = subprocess.run(
        ["git", "-C", str(repo), "rev-parse", "HEAD"], check=True, capture_output=True, text=True
    ).stdout.strip()
    (repo / "src" / "a.cpp").write_text("changed\n")
    (repo / "src" / "d.cpp").write_text("added\n")
    git(repo, "add", "-A")
    git(repo, "rm", "-q", "src/b.cpp")
    git(repo, "commit", "-q", "-m", "change")
    (repo / "src" / "c.cpp").write_text("changed without a commit\n")
    (repo / "src" / "e.cpp").write_text("added without a commit\n")

    assert sorted(changed_sources(base)) == [
        repo / "src" / "a.cpp",
        repo / "src" / "c.cpp",
        repo / "src" / "d.cpp",
        repo / "src" / "e.cpp",
    ]


def test_changed_sources_requires_a_resolvable_revision(tmp_path, monkeypatch):
    repo = tmp_path / "repo"
    repo.mkdir()
    git(repo, "init", "-q")
    monkeypatch.setattr(run_clang_tidy, "ROOT", repo)

    with pytest.raises(CheckError, match="git merge-base failed"):
        changed_sources(NO_SUCH_REVISION)


def test_code_generating_targets_names_the_targets_with_qt_code_generators(project):
    root, build_dir = project
    autogen_include = f"-I{build_dir}/src/zrythm_utils_lib_autogen/include"
    with_qt = root / "src" / "a.cpp"
    without_qt = root / "src" / "b.cpp"
    write_database(build_dir, [(with_qt, autogen_include), (without_qt, "")])
    checks = {check.path: check for check in project_compile_commands(build_dir)}

    assert code_generating_targets([checks[with_qt], checks[without_qt]]) == [
        "zrythm_utils_lib_autogen"
    ]


def test_generate_code_builds_the_target_that_generates_headers(
    project, tmp_path, monkeypatch, fake_bin
):
    root, build_dir = project
    write_database(build_dir, [(root / "src" / "a.cpp", "")])
    record = tmp_path / "cmake_arguments"
    monkeypatch.setenv("RECORD", str(record))
    write_fake_program(fake_bin, "cmake", 'echo "$*" > "$RECORD"\n')

    generate_code(build_dir, project_compile_commands(build_dir))
    assert record.read_text().split() == [
        "--build",
        str(build_dir),
        "--target",
        "generate_headers",
    ]


def test_generate_code_builds_the_qt_code_generators_of_the_checked_sources(
    project, tmp_path, monkeypatch, fake_bin
):
    root, build_dir = project
    autogen_include = f"-I{build_dir}/src/zrythm_utils_lib_autogen/include"
    with_qt = root / "src" / "a.cpp"
    write_database(build_dir, [(with_qt, autogen_include)])
    record = tmp_path / "cmake_arguments"
    monkeypatch.setenv("RECORD", str(record))
    write_fake_program(fake_bin, "cmake", 'echo "$*" > "$RECORD"\n')

    generate_code(build_dir, project_compile_commands(build_dir))
    assert record.read_text().split() == [
        "--build",
        str(build_dir),
        "--target",
        "zrythm_utils_lib_autogen",
        "generate_headers",
    ]


def test_include_directories_lists_the_directories_in_search_order(project):
    root, build_dir = project
    source = root / "src" / "a.cpp"
    # A relative directory is relative to the directory the compile command runs in
    relative = source.parent / "relative"
    write_database(
        build_dir,
        [
            (
                source,
                f"-I{build_dir}/plain -isystem {build_dir}/system -iquote {build_dir}/quote -I relative",
            )
        ],
    )

    assert include_directories(project_compile_commands(build_dir)[0].entry) == [
        (True, f"{build_dir}/quote"),
        (False, f"{build_dir}/plain"),
        (False, "relative"),
        (False, f"{build_dir}/system"),
    ]


def test_includes_file_returns_the_path_clang_gives_an_included_header(project):
    root, build_dir = project
    header = root / "src" / "utils" / "h.h"
    header.parent.mkdir(parents=True)
    header.write_text("x\n")
    quoted = root / "src" / "quoted.cpp"
    angled = root / "tests" / "angled.cpp"
    by_name = root / "tests" / "by_name.cpp"
    other_dir = root / "tests" / "other_dir.cpp"
    angle_without_dir = root / "tests" / "angle_without_dir.cpp"
    src_include = f"-I{root}/src"
    sources = {
        quoted: ('#include "utils/h.h"\n', ""),
        angled: ("#include <utils/h.h>\n", src_include),
        by_name: ("#include <h.h>\n", f"-I{root}/src/utils"),
        # A quoted include searches the directory of the source before the include directories
        other_dir: ('#include "h.h"\n', src_include),
        # An angle include does not search a -iquote directory
        angle_without_dir: ("#include <utils/h.h>\n", f"-iquote {root}/src"),
    }
    for source, (text, _) in sources.items():
        source.parent.mkdir(parents=True, exist_ok=True)
        source.write_text(text)
    write_database(build_dir, [(source, extra) for source, (_, extra) in sources.items()])
    entries = {check.path: check.entry for check in project_compile_commands(build_dir)}

    path = f"{root}/src/utils/h.h"

    assert includes_file(quoted, entries[quoted], header) == path
    assert includes_file(angled, entries[angled], header) == path
    assert includes_file(by_name, entries[by_name], header) == path
    assert includes_file(other_dir, entries[other_dir], header) is None
    assert includes_file(angle_without_dir, entries[angle_without_dir], header) is None


def test_includes_file_keeps_the_spelling_of_the_include(project):
    root, build_dir = project
    (root / "src" / "sub").mkdir(parents=True)
    header = root / "src" / "h.h"
    header.write_text("x\n")
    dotted = root / "src" / "dotted.cpp"
    dotted.write_text('#include "./h.h"\n')
    trailing = root / "tests" / "trailing.cpp"
    trailing.parent.mkdir()
    trailing.write_text('#include "sub/../h.h"\n')
    # The include directory of the second command ends with a separator
    write_database(build_dir, [(dotted, ""), (trailing, f"-I{root}/src/")])
    entries = {check.path: check.entry for check in project_compile_commands(build_dir)}

    assert includes_file(dotted, entries[dotted], header) == f"{root}/src/./h.h"
    assert includes_file(trailing, entries[trailing], header) == f"{root}/src/sub/../h.h"


def test_header_checks_takes_the_first_includer(project):
    root, build_dir = project
    (root / "src").mkdir()
    header = root / "src" / "h.h"
    header.write_text("x\n")
    first = root / "src" / "a.cpp"
    second = root / "src" / "b.cpp"
    without = root / "src" / "c.cpp"
    lone = root / "src" / "lone.h"
    lone.write_text("x\n")
    for source, text in {
        first: '#include "h.h"\n',
        second: '#include "h.h"\n',
        without: "#include <vector>\n",
    }.items():
        source.write_text(text)
    write_database(build_dir, [(without, ""), (first, "-DFIRST"), (second, "-DSECOND")])
    project_entries = project_compile_commands(build_dir)
    entry_of = {check.path: check.entry for check in project_entries}

    assert header_checks(project_entries, [header, lone]) == (
        [Check(header, entry_of[first], f"{root}/src/h.h")],
        [lone],
    )


def test_header_checks_takes_a_source_that_includes_the_header_through_other_headers(project):
    root, build_dir = project
    (root / "src" / "sub").mkdir(parents=True)
    leaf = root / "src" / "sub" / "leaf.h"
    leaf.write_text("x\n")
    aggregator = root / "src" / "aggregator.h"
    # An angle include: the header is found through the include directory of the compile command
    aggregator.write_text("#include <sub/leaf.h>\n")
    middle = root / "src" / "middle.h"
    middle.write_text('#include "aggregator.h"\n')
    source = root / "src" / "a.cpp"
    source.write_text('#include "middle.h"\n')
    write_database(build_dir, [(source, f"-I{root}/src")])
    (entry,) = [check.entry for check in project_compile_commands(build_dir)]

    assert header_checks(project_compile_commands(build_dir), [leaf]) == (
        [Check(leaf, entry, f"{root}/src/sub/leaf.h")],
        [],
    )


def test_header_checks_names_a_header_as_the_compile_command_spells_its_paths(project):
    root, build_dir = project
    (root / "src").mkdir()
    leaf = root / "src" / "leaf.h"
    leaf.write_text("x\n")
    aggregator = root / "src" / "agg.h"
    aggregator.write_text('#include "leaf.h"\n')
    source = root / "src" / "a.cpp"
    source.write_text('#include "agg.h"\n')
    # Every path is relative to the directory the compile command runs in
    (build_dir / "compile_commands.json").write_text(
        json.dumps(
            [
                {
                    "directory": str(build_dir),
                    "file": "../../src/a.cpp",
                    "arguments": ["c++", "-I../../src", "-c", "../../src/a.cpp"],
                }
            ]
        )
    )
    (check,) = project_compile_commands(build_dir)
    assert check.path == source

    assert includes_file(source, check.entry, aggregator.resolve()) == "../../src/agg.h"
    assert header_checks([check], [leaf]) == ([Check(leaf, check.entry, "../../src/leaf.h")], [])


def test_without_pch_load_keeps_the_include_of_the_precompiled_header():
    arguments = [
        "clang++",
        "-DFOO",
        "-Xclang",
        "-include-pch",
        "-Xclang",
        "/build/cmake_pch.hxx.pch",
        "-Xclang",
        "-include",
        "-Xclang",
        "/build/cmake_pch.hxx",
        "-c",
        "a.cpp",
    ]

    assert without_pch_load(arguments) == [
        "clang++",
        "-DFOO",
        "-Xclang",
        "-include",
        "-Xclang",
        "/build/cmake_pch.hxx",
        "-c",
        "a.cpp",
    ]


def test_write_compile_commands_leaves_out_the_precompiled_header_load(project, tmp_path):
    root, build_dir = project
    pch_dir = build_dir / "src" / "CMakeFiles" / "app.dir"
    pch_include = f"-Xclang -include -Xclang {pch_dir}/cmake_pch.hxx"
    pch_load = f"-Xclang -include-pch -Xclang {pch_dir}/cmake_pch.hxx.pch {pch_include}"
    source = root / "src" / "a.cpp"
    test = root / "tests" / "t.cpp"
    # The compile command of an entry is either a string or a list
    (build_dir / "compile_commands.json").write_text(
        json.dumps(
            [
                {
                    "directory": str(build_dir),
                    "file": str(source),
                    "command": f"clang++ -c {source} {pch_load}",
                },
                {
                    "directory": str(root),
                    "file": "tests/t.cpp",
                    "arguments": ["clang++", "-c", "tests/t.cpp", *pch_load.split()],
                },
            ]
        )
    )

    write_compile_commands(tmp_path, build_dir)

    assert json.loads((tmp_path / "compile_commands.json").read_text()) == [
        {
            "directory": str(build_dir),
            "file": str(source),
            "arguments": ["clang++", "-c", str(source), *pch_include.split()],
        },
        {
            "directory": str(root),
            "file": str(test),
            "arguments": ["clang++", "-c", "tests/t.cpp", *pch_include.split()],
        },
    ]


def test_check_runs_clang_tidy_on_a_database_without_the_precompiled_header_load(
    project, tmp_path, monkeypatch, fake_bin
):
    root, build_dir = project
    sources = [root / "src" / name for name in ("a.cpp", "b.cpp", "c.cpp")]
    pch_load = "-Xclang -include-pch -Xclang /build/cmake_pch.hxx.pch"
    write_database(build_dir, [(source, pch_load) for source in sources])
    copies = tmp_path / "databases"
    copies.mkdir()
    monkeypatch.setenv("COPIES", str(copies))
    write_fake_program(
        fake_bin,
        "clang-tidy",
        # $2 is the directory of the compile database and $4 the source file
        'cp "$2/compile_commands.json" "$COPIES/$(basename "$4")"\n'
        'case "$4" in *b.cpp) exit 1 ;; *c.cpp) exit 139 ;; esac\n',
    )

    failed, conflicted, output = check(project_compile_commands(build_dir), build_dir, 2)
    assert failed == [(sources[1], 1), (sources[2], 139)]
    assert (conflicted, output) == ([], "")
    # Each clang-tidy process read the database of all three sources, without the load
    expected = [
        {
            "directory": str(source.parent),
            "file": str(source),
            "arguments": ["c++", "-c", str(source)],
        }
        for source in sources
    ]
    for source in sources:
        assert json.loads((copies / source.name).read_text()) == expected


def test_check_with_fix_applies_each_fix_once_and_then_formats(
    project, tmp_path, monkeypatch, fake_bin
):
    root, build_dir = project
    header = root / "src" / "h.h"
    header.parent.mkdir()
    header.write_text("x\n")
    sources = [root / "src" / name for name in ("a.cpp", "b.cpp")]
    write_database(build_dir, [(source, "") for source in sources])
    fix_file = tmp_path / "fixes.yaml"
    # The same fix listed twice in the file, and once more under another
    # spelling of the path of the header
    other_spelling = root / "src" / ".." / "src" / "h.h"
    write_fix_file(fix_file, [(header, "y"), (header, "y"), (other_spelling, "y")])
    records, format_record = write_fix_tools(fake_bin, tmp_path, monkeypatch, fix_file)
    apply_record = tmp_path / "apply"
    merged = tmp_path / "merged.yaml"
    monkeypatch.setenv("APPLY", str(apply_record))
    monkeypatch.setenv("MERGED", str(merged))
    write_fake_program(
        fake_bin,
        "clang-apply-replacements",
        'printf "%s\\n" "$*" > "$APPLY"\ncp "$1"/*.yaml "$MERGED"\n',
    )

    assert check(project_compile_commands(build_dir), build_dir, 2, fix=True) == ([], [], "")

    for source in sources:
        # The first pass exports the fixes of the checks that count as
        # errors; the second is the full check
        fix_pass, full_check = [
            shlex.split(run) for run in (records / source.name).read_text().splitlines()
        ]
        assert fix_pass[fix_pass.index("-checks") + 1] == "-*,check-a,check-b"
        assert fix_pass[fix_pass.index("--export-fixes") + 1].endswith(".yaml")
        assert "-checks" not in full_check
        assert "--export-fixes" not in full_check
        assert fix_pass[-1] == full_check[-1] == str(source)
    # The tool takes the directory of the merged fix file and nothing else
    apply_arguments = apply_record.read_text().split()
    assert len(apply_arguments) == 1 and apply_arguments[0].endswith("merged")
    replacements = yaml.safe_load(merged.read_text())["Diagnostics"][0]["DiagnosticMessage"][
        "Replacements"
    ]
    assert replacements == [
        {"FilePath": str(header), "Offset": 0, "Length": 1, "ReplacementText": "y"}
    ]
    assert format_record.read_text().split() == ["--style=file", "-i", str(header)]


def test_main_fix_applies_the_fixes_of_the_checks_that_count_as_errors(
    project, tmp_path, monkeypatch, fake_bin, capsys
):
    root, build_dir = project
    header = root / "src" / "h.h"
    header.parent.mkdir()
    header.write_text("x\n")
    write_database(build_dir, [(root / "src" / "a.cpp", "")])
    fix_file = tmp_path / "fixes.yaml"
    write_fix_file(fix_file, [(header, "y")])
    records, format_record = write_fix_tools(fake_bin, tmp_path, monkeypatch, fix_file)
    write_fake_program(fake_bin, "clang-apply-replacements", "")

    assert main(["-p", str(build_dir), "--fix"]) == 0

    out = capsys.readouterr().out
    assert "Applied fixes to 1 files and formatted them." in out
    assert "clang-tidy reports no errors." in out
    (fix_pass,) = [
        shlex.split(run)
        for run in (records / "a.cpp").read_text().splitlines()
        if "-checks" in run
    ]
    assert fix_pass[fix_pass.index("-checks") + 1] == "-*,check-a,check-b"
    assert format_record.read_text().split() == ["--style=file", "-i", str(header)]


def test_main_fails_when_fixes_cannot_be_applied(
    project, tmp_path, monkeypatch, fake_bin, capsys
):
    root, build_dir = project
    header = root / "src" / "h.h"
    header.parent.mkdir()
    header.write_text("x\n")
    write_database(build_dir, [(root / "src" / "a.cpp", "")])
    fix_file = tmp_path / "fixes.yaml"
    write_fix_file(fix_file, [(header, "y")])
    write_fix_tools(fake_bin, tmp_path, monkeypatch, fix_file)
    write_fake_program(
        fake_bin,
        "clang-apply-replacements",
        'echo "cannot read the fix file" >&2\nexit 2\n',
    )

    assert main(["-p", str(build_dir), "--fix"]) == 2
    err = capsys.readouterr().err
    assert "error: clang-apply-replacements failed:" in err
    assert "cannot read the fix file" in err


def test_main_keeps_the_contents_of_a_file_whose_fixes_conflict(
    project, tmp_path, monkeypatch, fake_bin, capsys
):
    root, build_dir = project
    header = root / "src" / "h.h"
    header.parent.mkdir()
    header.write_text("x\n")
    write_database(build_dir, [(root / "src" / "a.cpp", "")])
    fix_file = tmp_path / "fixes.yaml"
    # Two fixes that start at the same position
    write_fix_file(fix_file, [(header, "y"), (header, "z")])
    _, format_record = write_fix_tools(fake_bin, tmp_path, monkeypatch, fix_file)
    monkeypatch.setenv("HEADER", str(header))
    write_fake_program(
        fake_bin,
        "clang-apply-replacements",
        # Applies the first fix, then names the conflict and fails
        'printf "y" > "$HEADER"\n'
        'echo "New replacement: $HEADER: 0:+1:\\"z\\"" >&2\n'
        'echo "Existing replacement: $HEADER: 0:+1:\\"y\\"" >&2\n'
        "exit 1\n",
    )

    assert main(["-p", str(build_dir), "--fix"]) == 0

    out = capsys.readouterr().out
    assert "Some fixes conflict" in out
    assert "src/h.h" in out
    assert header.read_text() == "x\n"
    assert not format_record.exists()


def test_merge_fixes_resolves_a_relative_path_against_the_directory_of_the_source(tmp_path):
    header = tmp_path / "src" / "h.h"
    header.parent.mkdir()
    header.write_text("x\n")
    fixes = tmp_path / "fixes.yaml"
    write_fix_file(fixes, [("../src/h.h", "y")])
    merged = tmp_path / "merged"
    merged.mkdir()

    changed = merge_fixes(
        run_clang_tidy.fix_yaml(),
        [fixes],
        {"/project/src/a.cpp": str(tmp_path / "src")},
        tmp_path,
        merged / "fixes.yaml",
    )

    assert changed == [header.resolve()]
    assert yaml.safe_load((merged / "fixes.yaml").read_text())["Diagnostics"][0][
        "DiagnosticMessage"
    ]["Replacements"] == [
        {"FilePath": str(header.resolve()), "Offset": 0, "Length": 1, "ReplacementText": "y"}
    ]


def test_main_fails_when_a_source_has_errors(project, fake_bin, capsys):
    root, build_dir = project
    write_database(
        build_dir, [(root / "src" / "a.cpp", ""), (root / "src" / "b.cpp", "")]
    )
    write_fake_program(fake_bin, "cmake", "")
    write_fake_program(
        fake_bin,
        "clang-tidy",
        'echo "checked $*"\ncase "$*" in *b.cpp) exit 1 ;; esac\n',
    )

    assert main(["-p", str(build_dir), "-j", "2"]) == 1
    out = capsys.readouterr().out
    assert "Checking 2 files" in out
    assert "clang-tidy reports errors in 1 of 2 files:" in out
    assert "src/b.cpp" in out


def test_main_fails_when_the_compile_database_cannot_be_written(
    project, monkeypatch, capsys, fake_bin
):
    root, build_dir = project
    write_database(build_dir, [(root / "src" / "a.cpp", "")])
    write_fake_program(fake_bin, "cmake", "")

    def cannot_create(*args, **kwargs):
        raise OSError("no temporary directory")

    monkeypatch.setattr(run_clang_tidy.tempfile, "TemporaryDirectory", cannot_create)

    assert main(["-p", str(build_dir)]) == 2
    assert "error: no temporary directory" in capsys.readouterr().err


def test_main_changed_since_checks_only_the_changed_sources(project, capsys):
    root, build_dir = project
    git(root, "init", "-q")
    (root / "src").mkdir()
    for name in ("a.cpp", "b.cpp"):
        (root / "src" / name).write_text("base\n")
    write_database(
        build_dir, [(root / "src" / "a.cpp", ""), (root / "src" / "b.cpp", "")]
    )
    git(root, "add", "-A")
    git(root, "commit", "-q", "-m", "base")
    base = subprocess.run(
        ["git", "-C", str(root), "rev-parse", "HEAD"], check=True, capture_output=True, text=True
    ).stdout.strip()
    (root / "src" / "a.cpp").write_text("changed\n")

    assert main(["-p", str(build_dir), "--changed-since", base, "--dry-run"]) == 0
    assert capsys.readouterr().out.splitlines() == ["Checking 1 files", "src/a.cpp"]


def test_main_changed_since_passes_when_no_source_changed(project, capsys):
    root, build_dir = project
    git(root, "init", "-q")
    (root / "src").mkdir()
    (root / "src" / "a.cpp").write_text("base\n")
    write_database(build_dir, [(root / "src" / "a.cpp", "")])
    git(root, "add", "-A")
    git(root, "commit", "-q", "-m", "base")
    base = subprocess.run(
        ["git", "-C", str(root), "rev-parse", "HEAD"], check=True, capture_output=True, text=True
    ).stdout.strip()

    assert main(["-p", str(build_dir), "--changed-since", base, "--dry-run"]) == 0
    assert capsys.readouterr().out.splitlines() == ["No files to check."]


def test_main_files_checks_only_the_named_sources(project, capsys):
    root, build_dir = project
    (root / "src").mkdir()
    for name in ("a.cpp", "b.cpp"):
        (root / "src" / name).write_text("x\n")
    write_database(
        build_dir, [(root / "src" / "a.cpp", ""), (root / "src" / "b.cpp", "")]
    )

    assert main(["-p", str(build_dir), "--files", "src/b.cpp", "--dry-run"]) == 0
    assert capsys.readouterr().out.splitlines() == ["Checking 1 files", "src/b.cpp"]


def test_main_files_accepts_an_absolute_path(project, capsys):
    root, build_dir = project
    source = root / "src" / "a.cpp"
    write_database(build_dir, [(source, "")])
    source.parent.mkdir()
    source.write_text("x\n")

    assert main(["-p", str(build_dir), "--files", str(source), "--dry-run"]) == 0
    assert capsys.readouterr().out.splitlines() == ["Checking 1 files", "src/a.cpp"]


def test_main_files_refuses_a_missing_or_non_source_path(project, capsys):
    root, build_dir = project
    write_database(build_dir, [(root / "src" / "a.cpp", "")])
    (root / "README.md").write_text("x\n")

    assert main(["-p", str(build_dir), "--files", "src/missing.cpp", "--dry-run"]) == 2
    assert "does not exist" in capsys.readouterr().err
    assert main(["-p", str(build_dir), "--files", "README.md", "--dry-run"]) == 2
    assert "not a C or C++ source" in capsys.readouterr().err


def test_main_files_notes_a_source_the_build_does_not_compile(project, capsys):
    root, build_dir = project
    write_database(build_dir, [(root / "src" / "a.cpp", "")])
    unbuilt = root / "src" / "unbuilt.cpp"
    unbuilt.parent.mkdir()
    unbuilt.write_text("x\n")

    assert main(["-p", str(build_dir), "--files", "src/unbuilt.cpp", "--dry-run"]) == 0
    assert capsys.readouterr().out.splitlines() == [
        "Not compiled by this build, so not checked: src/unbuilt.cpp",
        "No files to check.",
    ]


def test_main_files_checks_a_header_with_the_compile_command_of_its_first_includer(
    project, tmp_path, monkeypatch, fake_bin, capsys
):
    root, build_dir = project
    (root / "src").mkdir()
    header = root / "src" / "h.h"
    header.write_text("x\n")
    first = root / "src" / "a.cpp"
    second = root / "src" / "b.cpp"
    first.write_text('#include "h.h"\n')
    second.write_text('#include "h.h"\n')
    write_database(build_dir, [(first, "-DFIRST"), (second, "-DSECOND")])
    copies = tmp_path / "databases"
    copies.mkdir()
    monkeypatch.setenv("COPIES", str(copies))
    monkeypatch.setenv("HEADER", str(header))
    write_fake_program(fake_bin, "cmake", "")
    write_fake_program(
        fake_bin,
        "clang-tidy",
        # $2 is the directory of the compile database and the last argument the file to check
        'cp "$2/compile_commands.json" "$COPIES/database.json"\n'
        'for arg in "$@"; do last="$arg"; done\n'
        'printf "%s\\n" "$last" > "$COPIES/file"\n'
        'printf ". %s\\n" "$HEADER" >&2\n',
    )

    assert main(["-p", str(build_dir), "--files", "src/h.h"]) == 0

    out = capsys.readouterr().out
    assert out.splitlines() == ["Checking 1 files", "clang-tidy reports no errors."]
    assert (copies / "file").read_text().splitlines() == [str(header)]
    # The entry of the header has the compile command of the first source that includes it
    assert json.loads((copies / "database.json").read_text()) == [
        {"directory": str(first.parent), "file": str(header), "arguments": ["c++", "-c", str(first), "-DFIRST"]}
    ]


def test_main_files_notes_a_header_that_no_compiled_source_includes(project, capsys):
    root, build_dir = project
    (root / "src").mkdir()
    header = root / "src" / "lone.h"
    header.write_text("x\n")
    source = root / "src" / "a.cpp"
    source.write_text("#include <vector>\n")
    write_database(build_dir, [(source, "")])

    assert main(["-p", str(build_dir), "--files", "src/lone.h", "--dry-run"]) == 0
    assert capsys.readouterr().out.splitlines() == [
        "No compiled source includes src/lone.h, so it is not checked",
        "No files to check.",
    ]


@pytest.fixture
def header_project(project, monkeypatch):
    """Return the root, the build directory and a header that one source includes."""
    root, build_dir = project
    (root / "src").mkdir()
    header = root / "src" / "h.h"
    header.write_text("x\n")
    source = root / "src" / "a.cpp"
    source.write_text('#include "h.h"\n')
    write_database(build_dir, [(source, "")])
    monkeypatch.setenv("HEADER", str(header))
    return root, build_dir, header


def test_main_files_limits_the_report_of_a_header_to_the_header(
    header_project, tmp_path, monkeypatch, fake_bin, capsys
):
    root, build_dir, header = header_project
    record = tmp_path / "clang-tidy-arguments"
    monkeypatch.setenv("RECORD", str(record))
    write_fake_program(fake_bin, "cmake", "")
    write_fake_program(
        fake_bin,
        "clang-tidy",
        'printf "%s\\n" "$@" > "$RECORD"\n'
        'printf ". %s\\n" "$HEADER" >&2\n'
        'echo "a finding of the header"\n',
    )

    assert main(["-p", str(build_dir), "--files", "src/h.h"]) == 0

    arguments = record.read_text().splitlines()
    assert arguments[-1] == str(header)
    assert arguments[arguments.index("--line-filter") + 1] == json.dumps([{"name": str(header)}])
    assert "--extra-arg=-H" in arguments
    # The line of the include log is left out of the output
    captured = capsys.readouterr()
    assert captured.out.splitlines() == [
        "Checking 1 files",
        "a finding of the header",
        "clang-tidy reports no errors.",
    ]
    assert captured.err == ""


def test_main_fails_when_the_include_log_does_not_name_the_header(
    header_project, fake_bin, capsys
):
    root, build_dir, header = header_project
    write_fake_program(fake_bin, "cmake", "")
    write_fake_program(
        fake_bin,
        "clang-tidy",
        'printf ". %s\\n" "${HEADER%/*}/other/../h.h" >&2\n',
    )

    assert main(["-p", str(build_dir), "--files", "src/h.h"]) == 2

    captured = capsys.readouterr()
    assert captured.out.splitlines() == ["Checking 1 files"]
    assert captured.err.splitlines() == [
        f"error: clang-tidy does not open src/h.h under the name {header} "
        f"but under {header.parent}/other/../h.h; the header was not checked"
    ]


def test_main_files_fix_pass_limits_the_fixes_of_a_header_to_the_header(
    header_project, tmp_path, monkeypatch, fake_bin, capsys
):
    root, build_dir, header = header_project
    fix_file = tmp_path / "fixes.yaml"
    write_fix_file(fix_file, [(header, "y")])
    records, format_record = write_fix_tools(fake_bin, tmp_path, monkeypatch, fix_file)
    write_fake_program(fake_bin, "clang-apply-replacements", "")

    assert main(["-p", str(build_dir), "--files", "src/h.h", "--fix"]) == 0

    assert "clang-tidy reports no errors." in capsys.readouterr().out
    # The pass that exports the fixes and the full check both limit the report
    runs = (records / "h.h").read_text().splitlines()
    assert len(runs) == 2
    for run in runs:
        assert "--line-filter" in run and run.endswith(str(header))
        assert "--extra-arg=-H" in run
    assert "-checks" in runs[0] and "--export-fixes" in runs[0]
    assert "-checks" not in runs[1] and "--export-fixes" not in runs[1]
