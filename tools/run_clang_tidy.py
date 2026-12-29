#!/usr/bin/env python3
# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

"""Run clang-tidy on the C and C++ sources of the project.

Without options, checks every source file under src/ and tests/ that the
build directory compiles. With --changed-since REVISION, checks only the
source files that differ from REVISION, including uncommitted changes.
With --files PATH [PATH ...], checks only the named files, sources or
headers; the paths are relative to the project root or absolute. A
header is checked with the compile command of the first compiled source
that includes it, and the report holds the findings of the header only.
With --fix, applies the fixes that the checks which count as errors
suggest, formats the changed files with clang-format, and then checks
the result.

The build directory only needs to be configured, with unity builds off
(-DZRYTHM_UNITY_BUILD=OFF). clang-tidy reads the .clang-tidy file
closest to the file it checks: the file in the repository root, or the
file in tests/ for a file under tests/, which inherits the root file.
The configuration of a file applies to the headers it includes. A
header named with --files is checked with the configuration closest to
the header.

Exit status: 0 when clang-tidy reports no error, 1 when it reports an
error in at least one file, 2 when the check could not run.
"""

import argparse
import json
import os
import re
import shlex
import subprocess
import sys
import tempfile
import threading
from collections import deque
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from typing import NamedTuple

ROOT = Path(__file__).resolve().parents[1]
BUILD_DIR = ROOT / "conanbuild" / "Debug"
SOURCE_DIRS = ("src", "tests")
SOURCE_SUFFIXES = (".c", ".cc", ".cpp", ".cxx")
HEADER_SUFFIXES = (".h", ".hh", ".hpp", ".hxx")
# #include directive of a source: the quote character and the spelled path
INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*([<"])([^>"\n]+)[>"]', re.MULTILINE)
# Option of a compile command that adds an include directory
INCLUDE_OPTION = re.compile(r"^-(I|iquote|isystem)(.*)$")
# Lines of the include log of clang-tidy (-H): one dot per nesting level,
# a space, and the path clang gives the file
INCLUDE_LOG_LINE = re.compile(r"^\.+ .*\n", re.MULTILINE)
INCLUDE_LOG_PATH = re.compile(r"^\.+ (.*)$", re.MULTILINE)
# File CMake generates to compile a unity build batch
UNITY_SOURCE = re.compile(r"[\\/]Unity[\\/]unity_\d+_\w+\.\w+$")
# Line of clang-apply-replacements that names the file of two fixes that
# start at the same position, as "New replacement: <file>: <offset>:+<length>:"
CONFLICT = re.compile(r"^(?:New|Existing) replacement: (.*?): \d+:\+\d+:", re.MULTILINE)
# Target name in the include directory of the build step that generates Qt
# code for the target (<build>/<target>_autogen/include)
CODE_GENERATING_TARGET = re.compile(r"[\w.-]+(?=_autogen[\\/]include)")
# Build target that produces the headers that custom commands generate (see
# the generate_headers target in the root CMakeLists.txt)
GENERATED_HEADERS_TARGET = "generate_headers"
# Each clang-tidy process needs a few gigabytes of memory
DEFAULT_JOBS = max(1, (os.cpu_count() or 4) // 4)

OUTPUT_LOCK = threading.Lock()


class CheckError(Exception):
    """A problem that stops the check."""


class Check(NamedTuple):
    """A file to check.

    path is the file and entry its compile database entry: the entry of
    the file for a source, and the entry of the first compiled source
    that includes the file for a header. name is the path clang gives a
    header in the diagnostics of its including source; it is None for a
    source.
    """

    path: Path
    entry: dict
    name: str | None = None


def config_file():
    """Return the .clang-tidy file in the repository root."""
    return ROOT / ".clang-tidy"


def run(command, what):
    """Run a command and return its output; raise CheckError when it fails."""
    try:
        result = subprocess.run(command, capture_output=True, text=True, errors="replace")
    except OSError as error:
        raise CheckError(f"cannot run {command[0]}: {error}") from error
    if result.returncode != 0:
        raise CheckError(f"{what} failed:\n{result.stdout}{result.stderr}")
    return result.stdout


def is_source(path):
    """Return whether path is a C or C++ source under src/ or tests/."""
    try:
        relative = path.relative_to(ROOT)
    except ValueError:
        return False
    return relative.parts[0] in SOURCE_DIRS and path.suffix in SOURCE_SUFFIXES


def is_project_file(path):
    """Return whether path is a C or C++ source or header under src/ or tests/."""
    try:
        relative = path.relative_to(ROOT)
    except ValueError:
        return False
    return relative.parts[0] in SOURCE_DIRS and path.suffix in SOURCE_SUFFIXES + HEADER_SUFFIXES


def project_compile_commands(build_dir):
    """Return a Check for each project source the build directory compiles.

    A source compiled by several targets is listed once.
    """
    database = build_dir / "compile_commands.json"
    if not database.is_file():
        raise CheckError(f"{database} not found. Configure the build directory first.")
    commands = {}
    for entry in json.loads(database.read_text()):
        path = Path(entry["file"])
        if not path.is_absolute():
            path = Path(entry["directory"]) / path
        path = path.resolve()
        if UNITY_SOURCE.search(str(path)):
            raise CheckError(
                f"{database} belongs to a unity build. It lists the generated unity sources "
                "in place of the project's source files. Configure the build directory with "
                "-DZRYTHM_UNITY_BUILD=OFF."
            )
        if is_source(path):
            commands.setdefault(path, Check(path, entry))
    if not commands:
        raise CheckError(
            f"{database} lists no C or C++ source under {' or '.join(SOURCE_DIRS)}."
        )
    return list(commands.values())


def compiled_sources(build_dir):
    """Return the project sources the build directory compiles, each once."""
    return [check.path for check in project_compile_commands(build_dir)]


def changed_sources(revision):
    """Return the paths that differ from REVISION, committed or not.

    The comparison starts at the common ancestor of REVISION and HEAD and
    covers the working tree.
    """
    merge_base = run(
        ["git", "-C", str(ROOT), "merge-base", revision, "HEAD"], "git merge-base"
    ).strip()
    tracked = run(
        ["git", "-C", str(ROOT), "diff", "--name-only", "-z", "--diff-filter=ACMR", merge_base],
        "git diff",
    )
    untracked = run(
        ["git", "-C", str(ROOT), "ls-files", "-z", "--others", "--exclude-standard"],
        "git ls-files",
    )
    return [ROOT / name for name in (tracked + untracked).split("\0") if name]


def requested_file(name):
    """Return the resolved path of a source or header named on the command line.

    The path may be relative to the project root or absolute. Raise
    CheckError when the file does not exist or is not a C or C++ source
    or header under src/ or tests/.
    """
    path = Path(name)
    if not path.is_absolute():
        path = ROOT / path
    if not path.is_file():
        raise CheckError(f"{name} does not exist")
    path = path.resolve()
    if not is_project_file(path):
        raise CheckError(
            f"{name} is not a C or C++ source or header under {' or '.join(SOURCE_DIRS)}"
        )
    return path


def spelled_path(directory, name):
    """Return the path clang builds from a directory and a file name.

    Both keep their spelling; one separator stands between them.
    """
    if directory.endswith(os.sep):
        return directory + name
    return directory + os.sep + name


def include_directories(entry):
    """Return the include directories of a compile command in search order.

    Each is a pair of whether only a quoted include searches the
    directory, and the directory as the command spells it; a relative
    directory is relative to the directory the command runs in. The
    -iquote directories come first, then -I, then -isystem.
    """
    arguments = compile_arguments(entry)
    groups = {"iquote": [], "I": [], "isystem": []}
    index = 0
    while index < len(arguments):
        match = INCLUDE_OPTION.match(arguments[index])
        if match is None:
            index += 1
            continue
        kind, value = match.group(1), match.group(2)
        if value == "":
            index += 1
            if index >= len(arguments):
                break
            value = arguments[index]
        groups[kind].append(value)
        index += 1
    return [(True, directory) for directory in groups["iquote"]] + [
        (False, directory) for directory in groups["I"] + groups["isystem"]
    ]


def main_file_directory(entry):
    """Return the directory of the compiled file as the compile command spells it."""
    file = entry["file"]
    separator = file.rfind(os.sep)
    return file[:separator] if separator != -1 else "."


def spelled_file(entry, name):
    """Return the path of the file a spelled path names in the unit of entry.

    A relative spelled path is relative to the directory the compile
    command runs in.
    """
    path = Path(name)
    return path if path.is_absolute() else Path(entry["directory"]) / path


def include_spelling(entry, directory, quote, spelled):
    """Return the path clang gives an #include directive in the unit of entry, or None.

    The path is the directory clang finds the file in, as the compile
    command spells it, joined with the include as spelled. directory is
    the directory of the including file as clang names it; a quoted
    include searches it first. Every include then searches the include
    directories of the compile command. Return None when no directory
    holds a file the include names.
    """
    for quoted_only, candidate_directory in [(True, directory), *include_directories(entry)]:
        if quoted_only and quote != '"':
            continue
        candidate = spelled_path(candidate_directory, spelled)
        if spelled_file(entry, candidate).is_file():
            return candidate
    return None


def includes_of(path):
    """Return the #include directives of a file: the quote character and the spelled path of each."""
    try:
        text = path.read_text(errors="replace")
    except OSError:
        return []
    return INCLUDE.findall(text)


def includes_file(source, entry, header, directives=None):
    """Return the path clang gives header in source, or None when source does not include it.

    The path is the one clang prints in the diagnostics of source.
    directives holds the #include directives of source when the caller
    read them.
    """
    if directives is None:
        directives = includes_of(source)
    directory = main_file_directory(entry)
    for quote, spelled in directives:
        if Path(spelled).name != header.name:
            continue
        name = include_spelling(entry, directory, quote, spelled)
        if name is not None and spelled_file(entry, name).resolve() == header:
            return name
    return None


def project_files():
    """Return the C and C++ sources and headers under src/ and tests/, in path order."""
    return sorted(
        path
        for directory in SOURCE_DIRS
        if (ROOT / directory).is_dir()
        for path in (ROOT / directory).rglob("*")
        if path.suffix in SOURCE_SUFFIXES + HEADER_SUFFIXES and path.is_file()
    )


def resolve_include(quote, spelled, includer, directories):
    """Return the file that an #include directive of includer names, or None when it names none.

    A quoted include is searched in the directory of includer first. Every
    include is then searched in directories, in order.
    """
    for quoted_only, directory in [(True, str(includer.parent)), *directories]:
        if quoted_only and quote != '"':
            continue
        candidate = Path(spelled_path(directory, spelled))
        if candidate.is_file():
            return candidate.resolve()
    return None


def include_includers(project):
    """Return, for each project file, the #include directives of project files that name it.

    Each directive is (including file, quote character, spelled path). An
    include is searched in the directory of the including file (for a
    quoted include) and in the include directories of every compile
    command of project, which stands in for those of one translation unit.
    """
    directories = []
    for check in project:
        for _, directory in include_directories(check.entry):
            if directory not in directories:
                directories.append(directory)
    includers = {}
    for file in project_files():
        for quote, spelled in includes_of(file):
            target = resolve_include(quote, spelled, file, [(False, d) for d in directories])
            if target is not None:
                includers.setdefault(target, []).append((file, quote, spelled))
    return includers


def transitive_includer(compiled, includers, header):
    """Return the first compiled source that includes header through other headers.

    compiled maps each compiled source to its Check. The search starts at
    the files that include header directly and goes up to the files that
    include them. The result is (Check, the #include directives from the
    source to header), or None when no compiled source includes header.
    Each directive is (including file, quote character, spelled path).
    """
    pending = deque([(header, [])])
    seen = {header}
    while pending:
        file, chain = pending.popleft()
        if file in compiled and chain:
            return compiled[file], chain[::-1]
        for directive in includers.get(file, []):
            if directive[0] not in seen:
                seen.add(directive[0])
                pending.append((directive[0], [*chain, directive]))
    return None


def include_names(entry, chain, header):
    """Return the path clang gives each file of a chain of #include directives in the unit of entry.

    chain lists the directives from the compiled source down, each as
    (including file, quote character, spelled path). Each file is named
    as clang names it: the directory of the file that includes it, for a
    quoted include, or an include directory of the compile command, both
    as the command spells them. Return None when a directive names
    another file in the unit than the chain says.
    """
    directory = main_file_directory(entry)
    names = []
    for index, (_, quote, spelled) in enumerate(chain):
        target = chain[index + 1][0] if index + 1 < len(chain) else header
        name = include_spelling(entry, directory, quote, spelled)
        if name is None or spelled_file(entry, name).resolve() != target.resolve():
            return None
        names.append(name)
        separator = name.rfind(os.sep)
        directory = name[:separator] if separator != -1 else "."
    return names


def direct_header_check(project, header, directives):
    """Return the Check of a header that a compiled source includes directly, or None.

    The header is checked with the compile command of the first source
    that includes it. directives holds the #include directives of each
    compiled source.
    """
    target = header.resolve()
    for check in project:
        if check.path not in directives:
            directives[check.path] = includes_of(check.path)
        name = includes_file(check.path, check.entry, target, directives[check.path])
        if name is not None:
            return Check(header, check.entry, name)
    return None


def transitive_header_check(compiled, includers, header):
    """Return the Check of a header that a compiled source includes through other headers, or None."""
    target = header.resolve()
    source = transitive_includer(compiled, includers, target)
    if source is None:
        return None
    check, chain = source
    names = include_names(check.entry, chain, target)
    return None if names is None else Check(header, check.entry, names[-1])


def header_checks(project, headers):
    """Return the checks of the headers and the headers that no compiled source includes.

    project is the checks of the compiled sources, in order. A header is
    checked with the compile command of the first source that includes it
    directly and, when no source does, of the first source that includes
    it through other headers.
    """
    compiled = {check.path: check for check in project}
    directives = {}
    includers = None
    checks = []
    missing = []
    for header in headers:
        check = direct_header_check(project, header, directives)
        if check is None:
            if includers is None:
                includers = include_includers(project)
            check = transitive_header_check(compiled, includers, header)
        if check is None:
            missing.append(header)
        else:
            checks.append(check)
    return checks, missing


def code_generating_targets(checks):
    """Return the build targets that generate code included by the files to check.

    A target with a Qt code generator has an include directory named after
    it (<target>_autogen/include). Its generated files, such as moc files,
    exist only after the target's build step ran.

    checks holds a Check per file to check.
    """
    targets = set()
    for entry in [check.entry for check in checks]:
        command = entry.get("command") or " ".join(entry.get("arguments", []))
        match = CODE_GENERATING_TARGET.search(command)
        if match:
            targets.add(match.group() + "_autogen")
    return sorted(targets)


def generate_code(build_dir, checks):
    """Run the build steps that produce the code and the headers the files to check include."""
    targets = [*code_generating_targets(checks), GENERATED_HEADERS_TARGET]
    run(["cmake", "--build", str(build_dir), "--target", *targets], "the code generators of the build")


def compile_arguments(entry):
    """Return the arguments of the compile command of a database entry."""
    if "arguments" in entry:
        return list(entry["arguments"])
    return shlex.split(entry["command"])


def without_pch_load(arguments):
    """Return the compile arguments without the load of the precompiled header.

    The precompiled header file is created by the build, so it is missing
    in a build directory that was only configured, and clang-tidy fails
    the file when it cannot load it. The header itself stays included as
    source by the -include option that follows the load.
    """
    kept = []
    index = 0
    while index < len(arguments):
        # The load is -Xclang -include-pch -Xclang <precompiled header file>
        if arguments[index : index + 2] == ["-Xclang", "-include-pch"]:
            index += 4
        else:
            kept.append(arguments[index])
            index += 1
    return kept


def write_compile_commands(directory, build_dir, checks=None):
    """Write to directory the compile database for clang-tidy to use.

    The database holds the project sources of the build directory without
    the load of the precompiled header: one entry per file to check. A
    header gets the entry of the source that includes it, with the path
    of the header. clang-tidy takes the directory as its -p argument in
    place of the build directory. Without checks, the database holds
    every project source of the build directory.
    """
    if checks is None:
        checks = project_compile_commands(build_dir)
    database = [
        {
            "directory": check.entry["directory"],
            "file": str(check.path),
            "arguments": without_pch_load(compile_arguments(check.entry)),
        }
        for check in checks
    ]
    (directory / "compile_commands.json").write_text(json.dumps(database))


def check_file(check, command, report):
    """Run one clang-tidy command and return its exit status.

    With report, the output of the command is printed as one block. For a
    header, the command logs the files clang opens and limits the report
    to the path of its line filter, so the log must name the header as
    the filter does; the lines of the log are left out of the output.
    """
    try:
        result = subprocess.run(command, capture_output=True, text=True, errors="replace")
    except OSError as error:
        raise CheckError(f"cannot run clang-tidy: {error}") from error
    stderr = result.stderr
    if check.name is not None:
        named = [path for path in INCLUDE_LOG_PATH.findall(stderr) if path.endswith(os.sep + check.path.name)]
        if check.name not in named:
            raise CheckError(
                f"clang-tidy does not open {check.path.relative_to(ROOT)} under the name {check.name}"
                + (f" but under {', '.join(named)}" if named else "")
                + "; the header was not checked"
            )
        stderr = INCLUDE_LOG_LINE.sub("", stderr)
    if report:
        # The processes finish in any order; each output is printed as one block
        with OUTPUT_LOCK:
            sys.stdout.write(result.stdout)
            sys.stderr.write(stderr)
            sys.stdout.flush()
            sys.stderr.flush()
    return result.returncode


def check_arguments(check, export_dir):
    """Return the clang-tidy arguments of one file to check.

    A header is checked through its including source, so the report is
    limited to the path clang gives the header. With export_dir, the run
    writes the fixes it suggests to a new file of that directory.
    """
    arguments = []
    if check.name is not None:
        arguments += ["--extra-arg=-H", "--line-filter", json.dumps([{"name": check.name}])]
    if export_dir is not None:
        descriptor, export_file = tempfile.mkstemp(suffix=".yaml", dir=export_dir)
        os.close(descriptor)
        arguments += ["--export-fixes", export_file]
    return arguments


def run_checks(checks, database_dir, jobs, arguments=(), export_dir=None):
    """Run clang-tidy on each file to check; return the exit status of each run.

    The statuses are in the order of the checks. arguments is added to
    every clang-tidy command. With export_dir, each run also writes the
    fixes it suggests to export_dir, and the outputs are not printed: the
    check that follows reports what remains.
    """
    command = [
        "clang-tidy",
        "-p",
        str(database_dir),
        "--quiet",
        *arguments,
    ]
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        futures = [
            pool.submit(
                check_file,
                check,
                [*command, *check_arguments(check, export_dir), str(check.path)],
                export_dir is None,
            )
            for check in checks
        ]
        return [future.result() for future in futures]


def fix_yaml():
    """Return the YAML module, which --fix reads the config and the fix files with.

    Raise CheckError when PyYAML is not installed.
    """
    try:
        import yaml
    except ImportError as error:
        raise CheckError(
            "PyYAML is needed by --fix: python3 -m pip install -r requirements.txt"
        ) from error
    return yaml


def error_checks(yaml):
    """Return the checks that count as errors, as the .clang-tidy file in the repository root lists them."""
    config = yaml.safe_load(config_file().read_text()) or {}
    listed = config.get("WarningsAsErrors") or ""
    names = listed if isinstance(listed, list) else listed.split(",")
    checks = [str(name).strip() for name in names if str(name).strip()]
    if not checks:
        raise CheckError(
            f"{config_file()} lists no check in WarningsAsErrors, so there is nothing to fix."
        )
    return checks


def merge_fixes(yaml, fixes_files, directories, default_directory, destination):
    """Write the fixes of fixes_files to destination, each once; return the files they change.

    clang-apply-replacements applies a replacement once per path spelling
    and once per listing in a file. A header is exported once per source
    that includes it, with the path spelled as in the include directories,
    and two checks can suggest the same fix. The fixes are therefore
    merged by file, position, length and text before they are applied.

    directories maps the path of a source to the directory its compile
    command runs in. A relative path in the fix file of a source is
    relative to that directory, or to default_directory for a source that
    directories does not list.
    """
    replacements = {}
    for fixes_file in fixes_files:
        document = yaml.safe_load(fixes_file.read_text())
        if not document:
            continue
        base = Path(directories.get(str(document.get("MainSourceFile")), default_directory))
        for diagnostic in document.get("Diagnostics") or []:
            message = diagnostic.get("DiagnosticMessage") or {}
            for replacement in message.get("Replacements") or []:
                path = Path(replacement["FilePath"])
                if not path.is_absolute():
                    path = base / path
                fix = (
                    int(replacement["Offset"]),
                    int(replacement["Length"]),
                    str(replacement.get("ReplacementText", "")),
                )
                replacements.setdefault(path.resolve(), set()).add(fix)
    merged = {
        "MainSourceFile": str(ROOT),
        "Diagnostics": [
            {
                "DiagnosticName": "clang-tidy fixes",
                "DiagnosticMessage": {
                    "Message": "fixes of the checks that count as errors",
                    "FilePath": str(path),
                    "FileOffset": 0,
                    "Replacements": [
                        {
                            "FilePath": str(path),
                            "Offset": offset,
                            "Length": length,
                            "ReplacementText": text,
                        }
                        for offset, length, text in sorted(fixes)
                    ],
                },
            }
            for path, fixes in sorted(replacements.items())
        ],
    }
    destination.write_text(yaml.safe_dump(merged, default_style='"'))
    return sorted(replacements)


def apply_fixes(fixes_file):
    """Apply a merged fix file; return (exit status, output) of clang-apply-replacements.

    The output is empty when every fix was applied. The exit status is
    not 0 and the output names the two fixes that start at the same
    position when there is a conflict.
    """
    try:
        result = subprocess.run(
            ["clang-apply-replacements", str(fixes_file.parent)],
            capture_output=True,
            text=True,
            errors="replace",
        )
    except OSError as error:
        raise CheckError(f"cannot run clang-apply-replacements: {error}") from error
    return result.returncode, result.stdout + result.stderr


def restore_conflicts(output, contents):
    """Write back the saved contents of each file a conflict names; return these files.

    contents maps each file to its contents before the fixes were applied.
    """
    named = {Path(path).resolve() for path in CONFLICT.findall(output)}
    conflicted = sorted(path for path in contents if path in named)
    for path in conflicted:
        path.write_bytes(contents[path])
    return conflicted


def format_files(files):
    """Format files in place with the .clang-format file of the repository."""
    formatted = [
        str(path) for path in files if path.suffix in SOURCE_SUFFIXES + HEADER_SUFFIXES
    ]
    if formatted:
        run(["clang-format", "--style=file", "-i", *formatted], "clang-format")


def fix_errors(checks, database_dir, build_dir, jobs):
    """Apply the fixes of the checks that count as errors, then format the changed files.

    Return (the files whose fixes conflict, the output of
    clang-apply-replacements). A file whose fixes conflict keeps its
    contents. The output is empty when every fix was applied.

    checks holds a Check per file to check.
    """
    yaml = fix_yaml()
    checks_with_fixes = error_checks(yaml)
    print(f"Applying the fixes of the checks that count as errors: {', '.join(checks_with_fixes)}")
    directories = {str(check.path): check.entry["directory"] for check in checks}
    with tempfile.TemporaryDirectory() as fixes_dir:
        fixes_dir = Path(fixes_dir)
        run_checks(
            checks,
            database_dir,
            jobs,
            arguments=["-checks", "-*," + ",".join(checks_with_fixes)],
            export_dir=fixes_dir,
        )
        # clang-apply-replacements reads every fix file of the directory it
        # takes, so the merged file lives in a directory of its own
        merged_dir = fixes_dir / "merged"
        merged_dir.mkdir()
        merged = merged_dir / "fixes.yaml"
        changed = merge_fixes(
            yaml, sorted(fixes_dir.glob("*.yaml")), directories, build_dir, merged
        )
        if not changed:
            print("No fix to apply.")
            return [], ""
        contents = {path: path.read_bytes() for path in changed}
        status, output = apply_fixes(merged)
    conflicted = restore_conflicts(output, contents)
    if status != 0 and not conflicted:
        raise CheckError(f"clang-apply-replacements failed:\n{output}")
    fixed = [path for path in changed if path not in conflicted]
    format_files(fixed)
    print(f"Applied fixes to {len(fixed)} files and formatted them.")
    return conflicted, output


def check(checks, build_dir, jobs, fix=False):
    """Run clang-tidy on each file to check.

    Return ((source, exit status) of the failed runs, the files whose
    fixes conflict, the output of clang-apply-replacements). With fix, the
    fixes of the checks that count as errors are applied and formatted
    first, and the full check runs on the result.

    checks holds a Check per file to check.
    """
    sources = [check.path for check in checks]
    conflicted, output = [], ""
    with tempfile.TemporaryDirectory() as database_dir:
        database_path = Path(database_dir)
        write_compile_commands(database_path, build_dir, checks)
        if fix:
            conflicted, output = fix_errors(checks, database_path, build_dir, jobs)
        statuses = run_checks(checks, database_path, jobs)
    failed = [
        (source, status) for source, status in zip(sources, statuses) if status != 0
    ]
    return failed, conflicted, output


def positive_int(value):
    """Return value as an integer of at least 1."""
    number = int(value)
    if number < 1:
        raise argparse.ArgumentTypeError("must be at least 1")
    return number


def main(argv=None):
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument(
        "-p",
        "--build-dir",
        type=Path,
        default=BUILD_DIR,
        help="build directory that holds compile_commands.json (default: conanbuild/Debug)",
    )
    selection = parser.add_mutually_exclusive_group()
    selection.add_argument(
        "--changed-since",
        metavar="REVISION",
        help="check only the sources that differ from REVISION",
    )
    selection.add_argument(
        "--files",
        nargs="+",
        metavar="PATH",
        help="check only these files, sources or headers (paths relative to the project root or absolute)",
    )
    parser.add_argument(
        "-j",
        "--jobs",
        type=positive_int,
        default=DEFAULT_JOBS,
        help="number of clang-tidy processes to run at once (default: %(default)s)",
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="print the sources to check without running clang-tidy",
    )
    parser.add_argument(
        "--fix",
        action="store_true",
        help="apply the fixes of the checks that count as errors, then format the changed files",
    )
    args = parser.parse_args(argv)

    try:
        project = project_compile_commands(args.build_dir)
        compiled = {check.path: check for check in project}
        if args.changed_since:
            changed = set(changed_sources(args.changed_since))
            for path in sorted(changed):
                if is_source(path) and path not in compiled:
                    print(f"Not compiled by this build, so not checked: {path.relative_to(ROOT)}")
            checks = [check for check in project if check.path in changed]
        elif args.files:
            wanted = [requested_file(name) for name in args.files]
            checks = []
            headers = []
            for path in wanted:
                if is_source(path):
                    if path in compiled:
                        checks.append(compiled[path])
                    else:
                        print(f"Not compiled by this build, so not checked: {path.relative_to(ROOT)}")
                else:
                    headers.append(path)
            included, missing = header_checks(project, headers)
            checks += included
            for path in missing:
                print(f"No compiled source includes {path.relative_to(ROOT)}, so it is not checked")
        else:
            checks = project
        sources = [check.path for check in checks]
        if not sources:
            print("No files to check.")
            return 0
        print(f"Checking {len(sources)} files")
        if args.dry_run:
            for source in sources:
                print(source.relative_to(ROOT))
            return 0
        generate_code(args.build_dir, checks)
        failed, conflicted, output = check(
            checks, args.build_dir, args.jobs, fix=args.fix
        )
    except (CheckError, OSError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 2

    if output:
        if conflicted:
            print(
                "Some fixes conflict, so their files keep their contents. "
                "Each of these files has two fixes that start at the same position:"
            )
            for path in conflicted:
                print(f"  {path.relative_to(ROOT)}")
        else:
            print("clang-apply-replacements reported a problem:")
        sys.stdout.write(output)
    if not failed:
        print("clang-tidy reports no errors.")
        return 0
    print(f"clang-tidy reports errors in {len(failed)} of {len(sources)} files:")
    for source, status in failed:
        note = "" if status == 1 else f" (exit status {status})"
        print(f"  {source.relative_to(ROOT)}{note}")
    return 1


if __name__ == "__main__":
    sys.exit(main())
