#!/usr/bin/env python3
# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

"""Run clang-tidy on the C and C++ sources of the project.

Without options, checks every source file under src/ and tests/ that the
build directory compiles. With --changed-since REVISION, checks only the
source files that differ from REVISION, including uncommitted changes.
With --files PATH [PATH ...], checks only the named source files; the
paths are relative to the project root or absolute.
With --fix, applies the fixes that the checks which count as errors
suggest, formats the changed files with clang-format, and then checks
the result.

The build directory only needs to be configured, with unity builds off
(-DZRYTHM_UNITY_BUILD=OFF). The checks, the checks that count as errors
and the header filter come from the .clang-tidy file in the repository
root.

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
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD_DIR = ROOT / "conanbuild" / "Debug"
SOURCE_DIRS = ("src", "tests")
SOURCE_SUFFIXES = (".c", ".cc", ".cpp", ".cxx")
HEADER_SUFFIXES = (".h", ".hh", ".hpp", ".hxx")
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


def config_file():
    """Return the .clang-tidy file of the project."""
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


def project_compile_commands(build_dir):
    """Return (source path, compile database entry) for each project source.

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
            commands.setdefault(path, entry)
    if not commands:
        raise CheckError(
            f"{database} lists no C or C++ source under {' or '.join(SOURCE_DIRS)}."
        )
    return list(commands.items())


def compiled_sources(build_dir):
    """Return the project sources the build directory compiles, each once."""
    return [path for path, _ in project_compile_commands(build_dir)]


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


def requested_source(name):
    """Return the resolved path of a source named on the command line.

    The path may be relative to the project root or absolute. Raise
    CheckError when the file does not exist or is not a C or C++ source
    under src/ or tests/.
    """
    path = Path(name)
    if not path.is_absolute():
        path = ROOT / path
    if not path.is_file():
        raise CheckError(f"{name} does not exist")
    path = path.resolve()
    if not is_source(path):
        raise CheckError(f"{name} is not a C or C++ source under {' or '.join(SOURCE_DIRS)}")
    return path


def code_generating_targets(build_dir, sources):
    """Return the build targets that generate code included by sources.

    A target with a Qt code generator has an include directory named after
    it (<target>_autogen/include). Its generated files, such as moc files,
    exist only after the target's build step ran.
    """
    wanted = set(sources)
    targets = set()
    for path, entry in project_compile_commands(build_dir):
        if path not in wanted:
            continue
        command = entry.get("command") or " ".join(entry.get("arguments", []))
        match = CODE_GENERATING_TARGET.search(command)
        if match:
            targets.add(match.group() + "_autogen")
    return sorted(targets)


def generate_code(build_dir, sources):
    """Run the build steps that produce the code and the headers sources include."""
    targets = [*code_generating_targets(build_dir, sources), GENERATED_HEADERS_TARGET]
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


def write_compile_commands(directory, build_dir):
    """Write to directory the compile database for clang-tidy to use.

    The database holds the project sources of the build directory without
    the load of the precompiled header. clang-tidy takes the directory as
    its -p argument in place of the build directory.
    """
    database = [
        {
            "directory": entry["directory"],
            "file": str(path),
            "arguments": without_pch_load(compile_arguments(entry)),
        }
        for path, entry in project_compile_commands(build_dir)
    ]
    (directory / "compile_commands.json").write_text(json.dumps(database))


def check_file(command, report):
    """Run one clang-tidy command and return its exit status.

    With report, the output of the command is printed as one block.
    """
    try:
        result = subprocess.run(command, capture_output=True, text=True, errors="replace")
    except OSError as error:
        raise CheckError(f"cannot run clang-tidy: {error}") from error
    if report:
        # The processes finish in any order; each output is printed as one block
        with OUTPUT_LOCK:
            sys.stdout.write(result.stdout)
            sys.stderr.write(result.stderr)
            sys.stdout.flush()
            sys.stderr.flush()
    return result.returncode


def run_checks(sources, database_dir, jobs, arguments=(), export_dir=None):
    """Run clang-tidy on each source; return the exit status of each run.

    The statuses are in the order of the sources. arguments is added to
    every clang-tidy command. With export_dir, each run also writes the
    fixes it suggests to export_dir, and the outputs are not printed: the
    check that follows reports what remains.
    """
    command = [
        "clang-tidy",
        "--config-file",
        str(config_file()),
        "-p",
        str(database_dir),
        "--quiet",
        *arguments,
    ]
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        futures = []
        for source in sources:
            source_arguments = []
            if export_dir is not None:
                descriptor, export_file = tempfile.mkstemp(suffix=".yaml", dir=export_dir)
                os.close(descriptor)
                source_arguments = ["--export-fixes", export_file]
            futures.append(
                pool.submit(check_file, [*command, *source_arguments, str(source)], export_dir is None)
            )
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
    """Return the checks that count as errors, as the .clang-tidy file lists them."""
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


def fix_errors(sources, database_dir, build_dir, jobs):
    """Apply the fixes of the checks that count as errors, then format the changed files.

    Return (the files whose fixes conflict, the output of
    clang-apply-replacements). A file whose fixes conflict keeps its
    contents. The output is empty when every fix was applied.
    """
    yaml = fix_yaml()
    checks = error_checks(yaml)
    print(f"Applying the fixes of the checks that count as errors: {', '.join(checks)}")
    wanted = set(sources)
    directories = {
        str(path): entry["directory"]
        for path, entry in project_compile_commands(build_dir)
        if path in wanted
    }
    with tempfile.TemporaryDirectory() as fixes_dir:
        fixes_dir = Path(fixes_dir)
        run_checks(
            sources,
            database_dir,
            jobs,
            arguments=["-checks", "-*," + ",".join(checks)],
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


def check(sources, build_dir, jobs, fix=False):
    """Run clang-tidy on each source.

    Return ((source, exit status) of the failed runs, the files whose
    fixes conflict, the output of clang-apply-replacements). With fix, the
    fixes of the checks that count as errors are applied and formatted
    first, and the full check runs on the result.
    """
    conflicted, output = [], ""
    with tempfile.TemporaryDirectory() as database_dir:
        database_path = Path(database_dir)
        write_compile_commands(database_path, build_dir)
        if fix:
            conflicted, output = fix_errors(sources, database_path, build_dir, jobs)
        statuses = run_checks(sources, database_path, jobs)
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
        help="check only these source files (paths relative to the project root or absolute)",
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
        sources = compiled_sources(args.build_dir)
        if args.changed_since:
            changed = set(changed_sources(args.changed_since))
            for path in sorted(changed):
                if is_source(path) and path not in sources:
                    print(f"Not compiled by this build, so not checked: {path.relative_to(ROOT)}")
            sources = [source for source in sources if source in changed]
        elif args.files:
            wanted = [requested_source(name) for name in args.files]
            for path in wanted:
                if path not in sources:
                    print(f"Not compiled by this build, so not checked: {path.relative_to(ROOT)}")
            wanted_set = set(wanted)
            sources = [source for source in sources if source in wanted_set]
        if not sources:
            print("No source files to check.")
            return 0
        print(f"Checking {len(sources)} source files")
        if args.dry_run:
            for source in sources:
                print(source.relative_to(ROOT))
            return 0
        generate_code(args.build_dir, sources)
        failed, conflicted, output = check(
            sources, args.build_dir, args.jobs, fix=args.fix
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
