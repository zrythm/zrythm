#!/usr/bin/env python3
# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

"""Writes a tar archive of a git tree together with its submodules.

git archive leaves submodule directories empty. This script appends the
archive of each submodule, below the submodule's path, at the commit the
given tree records. Nested submodules are handled the same way. Paths with
the export-ignore attribute are left out, as in every git archive. The
uncompressed tar goes to stdout. A directory given with --add-dir is
appended after the tree and its submodules, below DEST_PATH. It holds
files that the tree lacks, such as generated files. A file of the directory
must not have the name of a file that the archive already holds, and no
file or directory that it adds goes below a file that the archive already
holds.

Usage: git_archive_with_submodules.py [--prefix PREFIX/]
                                      [--add-dir SOURCE_DIR=DEST_PATH]... <tree-ish>

Every submodule that goes into the archive must be checked out and have its
recorded commit available. With --add-dir, tree-ish must name a commit,
because the added files take the time of that commit. Git 2.40 or newer is
required.
"""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
import tarfile
from collections.abc import Sequence
from pathlib import Path, PurePosixPath
from typing import BinaryIO

BLOCK_SIZE = 512
RECORD_SIZE = 10240
END_OF_ARCHIVE = b"\0" * BLOCK_SIZE
# Layout of a header block, and the record types git archive writes.
TYPE_FLAG = slice(156, 157)
SIZE_FIELD = slice(124, 136)
DIRECTORY = b"5"
GLOBAL_HEADER = b"g"
# Records that carry the name or the link target of the member after them.
MEMBER_HEADER_TYPES = b"xLK"

SUBMODULE_MODE = b"160000"


class ArchiveError(Exception):
    """A tree, one of its submodules or a directory to add cannot be archived."""


def write_archive(
    repo: Path,
    tree_ish: str,
    prefix: str,
    output: BinaryIO,
    added_dirs: Sequence[tuple[Path, str]] = (),
) -> None:
    """Writes the uncompressed tar of tree_ish, with its submodules, to output.

    The output is the git archive of tree_ish with the archive of each
    submodule placed after it, below the submodule's path, and with the
    files of each directory of added_dirs placed after that, below the
    destination path of the directory. No file or directory of the tree, of
    a submodule or of an earlier added directory is replaced. Submodules
    under a path with the export-ignore attribute are left out as well.

    Args:
        repo: Root of the git checkout holding tree_ish.
        tree_ish: Commit, tag or tree to archive. A name of a commit when
            added_dirs is not empty, because the added files take the time
            of that commit.
        prefix: Directory path ending with a slash, put in front of every
            archive member. Empty for none.
        output: Stream the tar is written to.
        added_dirs: Directories to add, each as its path and its
            destination path below prefix.

    Raises:
        ArchiveError: A submodule is not checked out or lacks its recorded
            commit, git archive fails, tree_ish names no commit while
            directories are added, or a directory to add is missing or
            holds something other than files and directories, or would
            replace a file that the archive already holds.
    """
    time = _commit_time(repo, tree_ish) if added_dirs else 0
    for source, _ in added_dirs:
        if not source.is_dir():
            raise ArchiveError(f"directory to add does not exist: {source}")
    files, directories = (
        _archive_names(repo, tree_ish, prefix) if added_dirs else (set(), set())
    )
    written = _append_tree(repo, tree_ish, prefix, output, skip_root=False)
    for source, destination in added_dirs:
        written += _append_directory(
            source, f"{prefix}{destination}", time, output, files, directories
        )
    end = END_OF_ARCHIVE * 2
    output.write(end + b"\0" * (-(written + len(end)) % RECORD_SIZE))
    output.flush()


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument(
        "--prefix",
        default="",
        help="directory path put in front of every member, ending with '/'",
    )
    parser.add_argument(
        "--add-dir",
        action="append",
        default=[],
        metavar="SOURCE_DIR=DEST_PATH",
        help="directory whose files are added below DEST_PATH in the archive",
    )
    parser.add_argument("tree_ish", help="commit, tag or tree to archive")
    args = parser.parse_args(argv)
    if args.prefix and not args.prefix.endswith("/"):
        parser.error("--prefix must end with '/'")
    try:
        added_dirs = [_parse_added_dir(value) for value in args.add_dir]
    except ValueError as e:
        parser.error(str(e))
    try:
        write_archive(
            Path.cwd(), args.tree_ish, args.prefix, sys.stdout.buffer, added_dirs
        )
    except ArchiveError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    return 0


def _parse_added_dir(value: str) -> tuple[Path, str]:
    """Returns the source directory and the destination path of an --add-dir value.

    The destination path lies below the prefix of the archive, so it is
    relative and holds no parent directory.

    Raises:
        ValueError: The value is not SOURCE_DIR=DEST_PATH with a relative
            destination path.
    """
    source, separator, destination = value.partition("=")
    path = PurePosixPath(destination)
    if (
        not separator
        or not source
        or not path.parts
        or path.is_absolute()
        or ".." in path.parts
    ):
        raise ValueError(
            "--add-dir must be SOURCE_DIR=DEST_PATH with a relative "
            f"DEST_PATH, got {value!r}"
        )
    return Path(source), "/".join(path.parts)


def _commit_time(repo: Path, tree_ish: str) -> int:
    """Returns the time of the commit that tree_ish names, in seconds.

    Raises:
        ArchiveError: tree_ish names no commit.
    """
    resolved = subprocess.run(
        ["git", "rev-parse", "--verify", "--quiet", f"{tree_ish}^{{commit}}"],
        cwd=repo,
        capture_output=True,
        check=False,
    )
    if resolved.returncode != 0:
        raise ArchiveError(f"{tree_ish} names no commit")
    commit = resolved.stdout.decode("ascii").strip()
    return int(_git(repo, "log", "-1", "--format=%ct", commit).strip())


def _archive_names(
    repo: Path, tree_ish: str, prefix: str
) -> tuple[set[str], set[str]]:
    """Returns the names of the files and of the directories of tree_ish.

    The names are the ones the members have in the archive. The submodules
    are followed at the commits that tree_ish records, and each of them
    counts as a directory.

    Raises:
        ArchiveError: A submodule is not checked out or lacks its recorded
            commit, or git cannot list tree_ish.
    """
    files = {f"{prefix}{path}" for path in _tree_paths(repo, tree_ish)}
    directories = _directories_above(files)
    for path, commit in _submodules(repo, tree_ish):
        submodule = repo / path
        _check_commit(submodule, path, commit)
        sub_files, sub_directories = _archive_names(
            submodule, commit, f"{prefix}{path}/"
        )
        files |= sub_files
        directories |= sub_directories | {f"{prefix}{path}"}
    return files, directories


def _directories_above(names: set[str]) -> set[str]:
    """Returns the name of every directory above the given names."""
    directories = set()
    for name in names:
        directories.update(_directories_of(name))
    return directories


def _directories_of(name: str) -> list[str]:
    """Returns the names of the directories above name, the top one first."""
    parts = name.split("/")
    return ["/".join(parts[:end]) for end in range(1, len(parts))]


def _tree_paths(repo: Path, tree_ish: str) -> list[str]:
    """Returns the path of every file of tree_ish, without its submodules."""
    paths = []
    for record in _git(repo, "ls-tree", "-r", "-z", tree_ish).split(b"\0"):
        if not record:
            continue
        metadata, _, path = record.partition(b"\t")
        mode = metadata.split(b" ", 1)[0]
        if mode != SUBMODULE_MODE:
            paths.append(os.fsdecode(path))
    return paths


def _append_directory(
    source: Path,
    name: str,
    time: int,
    output: BinaryIO,
    files: set[str],
    directories: set[str],
) -> int:
    """Appends the files and directories below source to output, below name.

    The entries come in path order, so a directory comes before its
    contents. A file is a regular file with mode 0644 and a directory has
    mode 0755. The members belong to no user or group. A directory that the
    archive already holds gets no second entry. The names of the members are
    added to files and directories.

    Returns:
        The number of bytes written.

    Raises:
        ArchiveError: An entry is neither a file nor a directory, or the
            directory or one of its members has the name of a file that the
            archive already holds, or the directory or one of its members
            goes below a file that the archive already holds, or a file of
            the directory goes where the archive already holds a directory.
    """
    entries = []
    for path in sorted(
        source.rglob("*"), key=lambda path: path.relative_to(source).as_posix()
    ):
        member_name = f"{name}/{path.relative_to(source).as_posix()}"
        if path.is_symlink():
            raise ArchiveError(f"{path} is a symbolic link")
        if not (path.is_dir() or path.is_file()):
            raise ArchiveError(f"{path} is neither a file nor a directory")
        entries.append((member_name, path))
    for member_name, path in [(name, source), *entries]:
        if path.is_file() and member_name in directories:
            raise ArchiveError(
                f"the archive already holds the directory {member_name}"
            )
        if member_name in files:
            raise ArchiveError(f"the archive already holds the file {member_name}")
        for directory in _directories_of(member_name):
            if directory in files:
                raise ArchiveError(
                    f"the archive already holds the file {directory}, "
                    f"and {member_name} goes below it"
                )
    written = 0
    if name not in directories:
        written += _write_directory(name, time, output)
        directories.add(name)
    for member_name, path in entries:
        if path.is_dir():
            if member_name not in directories:
                written += _write_directory(member_name, time, output)
                directories.add(member_name)
        else:
            written += _write_file(member_name, path, time, output)
            files.add(member_name)
    return written


def _write_directory(name: str, time: int, output: BinaryIO) -> int:
    """Writes the header of a directory to output.

    Returns:
        The number of bytes written.
    """
    member = tarfile.TarInfo(name)
    member.type = tarfile.DIRTYPE
    member.mode = 0o755
    member.mtime = time
    header = member.tobuf(tarfile.PAX_FORMAT)
    output.write(header)
    return len(header)


def _write_file(name: str, path: Path, time: int, output: BinaryIO) -> int:
    """Writes the content of the file at path to output as the member name.

    Returns:
        The number of bytes written.
    """
    content = path.read_bytes()
    member = tarfile.TarInfo(name)
    member.mode = 0o644
    member.size = len(content)
    member.mtime = time
    header = member.tobuf(tarfile.PAX_FORMAT)
    padding = b"\0" * (-len(content) % BLOCK_SIZE)
    output.write(header + content + padding)
    return len(header) + len(content) + len(padding)


def _append_tree(
    repo: Path, tree_ish: str, prefix: str, output: BinaryIO, skip_root: bool
) -> int:
    """Appends the archive of tree_ish in repo to output, then its submodules'.

    The directory entry that git archive puts first is left out when
    skip_root is set: the parent tree already holds that entry.

    Returns:
        The number of bytes written.
    """
    written = _copy_archive(repo, tree_ish, prefix, output, skip_root)
    for path, commit in _submodules(repo, tree_ish):
        submodule = repo / path
        _check_commit(submodule, path, commit)
        written += _append_tree(
            submodule, commit, f"{prefix}{path}/", output, skip_root=True
        )
    return written


def _copy_archive(
    repo: Path, tree_ish: str, prefix: str, output: BinaryIO, skip_root: bool
) -> int:
    """Copies the git archive of tree_ish in repo to output.

    The end-of-archive marker is left out.

    Returns:
        The number of bytes written.
    """
    archive = subprocess.Popen(
        ["git", "archive", "--format=tar", f"--prefix={prefix}", tree_ish],
        cwd=repo,
        stdout=subprocess.PIPE,
    )
    try:
        written = _copy_members(archive.stdout, output, skip_root)
        failed = archive.wait() != 0
    except ValueError as e:
        raise ArchiveError(
            f"git archive wrote an unreadable tar header for {tree_ish} in {repo}"
        ) from e
    finally:
        archive.stdout.close()
        if archive.poll() is None:
            archive.kill()
        archive.wait()
    if failed:
        # git reports the reason on stderr
        raise ArchiveError(f"git archive failed for {tree_ish} in {repo}")
    return written


def _copy_members(source: BinaryIO, dest: BinaryIO, skip_root: bool) -> int:
    """Copies the tar members read from source to dest, up to the end marker.

    The first member is left out when skip_root is set. Header records go to
    dest together with the member they belong to, so a header record without
    a member after it is left out too.

    Returns:
        The number of bytes written.
    """
    written = 0
    global_records = bytearray()
    member_records = bytearray()
    while True:
        header = source.read(BLOCK_SIZE)
        if len(header) < BLOCK_SIZE or header == END_OF_ARCHIVE:
            return written
        content = source.read(_content_size(header))
        kind = header[TYPE_FLAG]
        if kind == GLOBAL_HEADER:
            global_records += header + content
        elif kind in MEMBER_HEADER_TYPES:
            member_records += header + content
        elif skip_root:
            skip_root = False
            if kind != DIRECTORY:
                raise ArchiveError("git archive does not start with a directory entry")
            member_records.clear()
        else:
            records = global_records + member_records
            global_records.clear()
            member_records.clear()
            records += header + content
            written += len(records)
            dest.write(records)


def _content_size(header: bytes) -> int:
    """Returns the size of the content after a tar header, in whole blocks."""
    size = int(header[SIZE_FIELD].rstrip(b"\0 ") or b"0", 8)
    return -(-size // BLOCK_SIZE) * BLOCK_SIZE


def _submodules(repo: Path, tree_ish: str) -> list[tuple[str, str]]:
    """Returns the path and commit of every submodule the archive holds.

    A submodule under a path with the export-ignore attribute is left out.
    """
    submodules = []
    for record in _git(repo, "ls-tree", "-r", "-z", tree_ish).split(b"\0"):
        if not record:
            continue
        metadata, _, path = record.partition(b"\t")
        mode, _, commit = metadata.split(b" ")
        if mode == SUBMODULE_MODE:
            submodules.append((os.fsdecode(path), commit.decode("ascii")))
    ignored = _export_ignored(repo, tree_ish, [path for path, _ in submodules])
    return [(path, commit) for path, commit in submodules if path not in ignored]


def _export_ignored(repo: Path, tree_ish: str, paths: list[str]) -> set[str]:
    """Returns the paths that git archive leaves out of tree_ish.

    A path is left out when it or a directory above it has the export-ignore
    attribute.
    """
    if not paths:
        return set()
    queried = set()
    for path in paths:
        queried.update(_path_and_directories_above(path))
    listing = _git(
        repo,
        "check-attr",
        "--source",
        tree_ish,
        "-z",
        "--stdin",
        "export-ignore",
        input=b"\0".join(os.fsencode(path) for path in sorted(queried)) + b"\0",
    )
    # -z prints path, attribute and value as NUL-separated triples
    fields = listing.split(b"\0")
    marked = {
        os.fsdecode(path)
        for path, value in zip(fields[0::3], fields[2::3])
        if value == b"set"
    }
    return {path for path in paths if _path_and_directories_above(path) & marked}


def _path_and_directories_above(path: str) -> set[str]:
    """Returns path together with every directory above it."""
    parts = path.split("/")
    return {"/".join(parts[:end]) for end in range(1, len(parts) + 1)}


def _git(repo: Path, *args: str, input: bytes = b"") -> bytes:
    """Runs git in repo with input on its stdin and returns its stdout."""
    result = subprocess.run(
        ["git", *args], cwd=repo, input=input, capture_output=True, check=False
    )
    if result.returncode != 0:
        detail = result.stderr.decode(errors="replace").strip()
        raise ArchiveError(f"git {' '.join(args)} failed in {repo}: {detail}")
    return result.stdout


def _check_commit(repo: Path, path: str, commit: str) -> None:
    """Raises ArchiveError unless repo is a git checkout that holds commit.

    Args:
        repo: Directory of a submodule.
        path: Path of the submodule, for the error message.
        commit: Commit the parent tree records for the submodule.
    """
    # A directory without a .git of its own makes git answer for the parent
    # repository.
    if (repo / ".git").exists():
        result = subprocess.run(
            ["git", "cat-file", "-e", f"{commit}^{{commit}}"],
            cwd=repo,
            capture_output=True,
            check=False,
        )
        if result.returncode == 0:
            return
    raise ArchiveError(
        f"submodule {path} is not checked out or does not contain commit {commit}. "
        "Run 'git submodule update --init --recursive' in the top-level checkout."
    )


if __name__ == "__main__":
    sys.exit(main())
