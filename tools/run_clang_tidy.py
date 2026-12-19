#!/usr/bin/env python3
# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

"""Run clang-tidy on the C and C++ sources of the project.

Without options, checks every source file under src/ and tests/ that the
build directory compiles. With --changed-since REVISION, checks only the
source files that differ from REVISION, including uncommitted changes.
With --files PATH [PATH ...], checks only the named source files; the
paths are relative to the project root or absolute.
With --fix, applies the fixes clang-tidy suggests where a check provides
them.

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
CONFIG_FILE = ROOT / ".clang-tidy"
SOURCE_DIRS = ("src", "tests")
SOURCE_SUFFIXES = (".c", ".cc", ".cpp", ".cxx")
# File CMake generates to compile a unity build batch
UNITY_SOURCE = re.compile(r"[\\/]Unity[\\/]unity_\d+_\w+\.\w+$")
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


def check_file(command):
    """Run clang-tidy on one source and return its exit status."""
    try:
        result = subprocess.run(command, capture_output=True, text=True, errors="replace")
    except OSError as error:
        raise CheckError(f"cannot run clang-tidy: {error}") from error
    # The processes finish in any order; each output is printed as one block
    with OUTPUT_LOCK:
        sys.stdout.write(result.stdout)
        sys.stderr.write(result.stderr)
        sys.stdout.flush()
        sys.stderr.flush()
    return result.returncode


def apply_fixes(fixes_dir):
    """Apply the fixes collected in fixes_dir with clang-apply-replacements."""
    output = run(
        ["clang-apply-replacements", "--format", "--ignore-insert-conflict", str(fixes_dir)],
        "clang-apply-replacements",
    )
    if output:
        sys.stdout.write(output)
        sys.stdout.flush()


def check(sources, build_dir, jobs, fix=False):
    """Run clang-tidy on each source; return (source, exit status) of the failed runs.

    With fix, each clang-tidy process exports its suggested fixes and
    clang-apply-replacements applies all of them after every process finishes.
    """
    with tempfile.TemporaryDirectory() as database_dir:
        database_path = Path(database_dir)
        write_compile_commands(database_path, build_dir)
        fixes_dir = database_path / "fixes"
        if fix:
            fixes_dir.mkdir()
        command = ["clang-tidy", "--config-file", str(CONFIG_FILE), "-p", database_dir, "--quiet"]
        with ThreadPoolExecutor(max_workers=jobs) as pool:
            futures = []
            for source in sources:
                arguments = [*command]
                if fix:
                    descriptor, export_file = tempfile.mkstemp(suffix=".yaml", dir=fixes_dir)
                    os.close(descriptor)
                    arguments.extend(["--export-fixes", export_file])
                arguments.append(str(source))
                futures.append(pool.submit(check_file, arguments))
            failed = []
            for source, future in zip(sources, futures):
                status = future.result()
                if status != 0:
                    failed.append((source, status))
        if fix:
            apply_fixes(fixes_dir)
    return failed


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
        help="apply the fixes clang-tidy suggests where a check provides them",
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
        failed = check(sources, args.build_dir, args.jobs, fix=args.fix)
    except (CheckError, OSError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 2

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
