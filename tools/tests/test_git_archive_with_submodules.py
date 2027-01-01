# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

import io
import os
import subprocess
import sys
import tarfile
from collections.abc import Sequence
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))

from git_archive_with_submodules import ArchiveError, write_archive

FILE = "100644"
EXECUTABLE = "100755"
SYMLINK = "120000"
SUBMODULE = "160000"
# Long enough that git archive needs an extra header record for the name.
LONG_NAME = "f" * 120 + ".txt"
# A well-formed commit id that exists in no repository.
ABSENT_COMMIT = "0123456789012345678901234567890123456789"

SCRIPT = ROOT / "scripts" / "git_archive_with_submodules.py"

# A member is its name, its info and its content, or None for anything that
# is not a regular file.
Member = tuple[str, tarfile.TarInfo, bytes | None]


@pytest.fixture(autouse=True)
def isolated_git_config(monkeypatch):
    """Keeps the user's and the system's git settings out of every git call."""
    monkeypatch.setenv("GIT_CONFIG_GLOBAL", os.devnull)
    monkeypatch.setenv("GIT_CONFIG_NOSYSTEM", "1")


def git(
    repo: Path,
    *args: str,
    content: bytes = b"",
    extra_env: dict[str, str] | None = None,
) -> str:
    """Runs git in repo, ignoring the user's and the system's git settings."""
    env = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")} | {
        "GIT_CONFIG_GLOBAL": os.devnull,
        "GIT_CONFIG_NOSYSTEM": "1",
        "GIT_AUTHOR_NAME": "Test",
        "GIT_AUTHOR_EMAIL": "test@example.com",
        "GIT_COMMITTER_NAME": "Test",
        "GIT_COMMITTER_EMAIL": "test@example.com",
    } | (extra_env or {})
    result = subprocess.run(
        ["git", "-C", str(repo), *args],
        input=content,
        capture_output=True,
        check=True,
        env=env,
    )
    return result.stdout.decode().strip()


def make_repo(path: Path) -> Path:
    """Creates an empty git repository at path."""
    path.mkdir(parents=True, exist_ok=True)
    git(path, "init", "-q", "-b", "main")
    return path


def commit(
    repo: Path,
    entries: dict[str, tuple[str, bytes]] | None = None,
    gitlinks: dict[str, str] | None = None,
) -> str:
    """Adds a commit to repo and returns its id.

    Args:
        repo: Repository to commit to.
        entries: Files by path, each as a git mode and content.
        gitlinks: Submodules by path, each as the commit they record.
    """
    index = {"GIT_INDEX_FILE": str(repo / "test-index")}
    for path, (mode, content) in (entries or {}).items():
        blob = git(repo, "hash-object", "-w", "--stdin", content=content)
        entry = f"{mode},{blob},{path}"
        git(repo, "update-index", "--add", "--cacheinfo", entry, extra_env=index)
    for path, submodule_commit in (gitlinks or {}).items():
        entry = f"{SUBMODULE},{submodule_commit},{path}"
        git(repo, "update-index", "--add", "--cacheinfo", entry, extra_env=index)
    tree = git(repo, "write-tree", extra_env=index)
    commit_id = git(repo, "commit-tree", tree, "-m", "test")
    git(repo, "update-ref", "HEAD", commit_id)
    return commit_id


def make_files(directory: Path, files: dict[str, bytes]) -> Path:
    """Creates directory with files, each at its path below the directory."""
    for name, content in files.items():
        path = directory / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(content)
    return directory


def archive_bytes(
    repo: Path,
    tree_ish: str,
    prefix: str = "",
    added_dirs: Sequence[tuple[Path, str]] = (),
) -> bytes:
    """Returns the archive write_archive writes for tree_ish."""
    output = io.BytesIO()
    write_archive(repo, tree_ish, prefix, output, added_dirs)
    return output.getvalue()


def raw_archive(repo: Path, tree_ish: str, prefix: str) -> bytes:
    """Returns what git archive alone writes for tree_ish."""
    return subprocess.run(
        [
            "git",
            "-C",
            str(repo),
            "archive",
            "--format=tar",
            f"--prefix={prefix}",
            tree_ish,
        ],
        capture_output=True,
        check=True,
    ).stdout


def members_of(archive: tarfile.TarFile) -> list[Member]:
    """Returns each member of archive, in archive order."""
    members = []
    for member in archive:
        data = archive.extractfile(member).read() if member.isreg() else None
        members.append((member.name, member, data))
    return members


def read_archive(
    repo: Path,
    tree_ish: str,
    prefix: str = "",
    added_dirs: Sequence[tuple[Path, str]] = (),
) -> list[Member]:
    """Returns the members of the archive of tree_ish, in archive order."""
    output = io.BytesIO(archive_bytes(repo, tree_ish, prefix, added_dirs))
    with tarfile.open(fileobj=output) as archive:
        return members_of(archive)


def names(members: list[Member]) -> list[str]:
    """Returns the sorted member names, with duplicates kept."""
    return sorted(name for name, _, _ in members)


def test_copies_tree_and_submodules_at_pinned_commits(tmp_path):
    inner = make_repo(tmp_path / "super/ext/sub/inner")
    inner_commit = commit(inner, {"nested.txt": (FILE, b"inner\n")})

    sub = make_repo(tmp_path / "super/ext/sub")
    pinned_commit = commit(
        sub,
        {"sub.txt": (FILE, b"pinned\n"), LONG_NAME: (FILE, b"long\n")},
        gitlinks={"inner": inner_commit},
    )
    commit(sub, {"sub.txt": (FILE, b"later\n")})

    top = make_repo(tmp_path / "super")
    top_commit = commit(
        top,
        {
            "main.txt": (FILE, b"main\n"),
            "run.sh": (EXECUTABLE, b"#!/bin/sh\n"),
            "link": (SYMLINK, b"main.txt"),
        },
        gitlinks={"ext/sub": pinned_commit},
    )

    members = read_archive(top, top_commit, "zrythm-test/")

    assert names(members) == [
        "zrythm-test",
        "zrythm-test/ext",
        "zrythm-test/ext/sub",
        "zrythm-test/ext/sub/" + LONG_NAME,
        "zrythm-test/ext/sub/inner",
        "zrythm-test/ext/sub/inner/nested.txt",
        "zrythm-test/ext/sub/sub.txt",
        "zrythm-test/link",
        "zrythm-test/main.txt",
        "zrythm-test/run.sh",
    ]
    assert {name: data for name, _, data in members if data is not None} == {
        "zrythm-test/main.txt": b"main\n",
        "zrythm-test/run.sh": b"#!/bin/sh\n",
        "zrythm-test/ext/sub/sub.txt": b"pinned\n",
        "zrythm-test/ext/sub/" + LONG_NAME: b"long\n",
        "zrythm-test/ext/sub/inner/nested.txt": b"inner\n",
    }
    info = {name: member for name, member, _ in members}
    assert info["zrythm-test/main.txt"].mode == 0o664
    assert info["zrythm-test/run.sh"].mode == 0o775
    assert info["zrythm-test/link"].issym()
    assert info["zrythm-test/link"].linkname == "main.txt"
    # the archive holds git's records only, with nothing added
    plain = sum(
        len(raw_archive(repo, rev, prefix))
        for repo, rev, prefix in (
            (top, top_commit, "zrythm-test/"),
            (sub, pinned_commit, "zrythm-test/ext/sub/"),
            (inner, inner_commit, "zrythm-test/ext/sub/inner/"),
        )
    )
    assert len(archive_bytes(top, top_commit, "zrythm-test/")) <= plain


def test_empty_submodule_is_an_empty_directory(tmp_path):
    sub = make_repo(tmp_path / "super/ext/sub")
    empty_commit = commit(sub)
    top = make_repo(tmp_path / "super")
    top_commit = commit(
        top, {"main.txt": (FILE, b"main\n")}, gitlinks={"ext/sub": empty_commit}
    )

    members = read_archive(top, top_commit, "zrythm-test/")

    assert names(members) == [
        "zrythm-test",
        "zrythm-test/ext",
        "zrythm-test/ext/sub",
        "zrythm-test/main.txt",
    ]
    assert {name: member for name, member, _ in members}["zrythm-test/ext/sub"].isdir()


def test_leaves_out_submodule_with_export_ignore(tmp_path):
    top = make_repo(tmp_path / "super")
    top_commit = commit(
        top,
        {
            ".gitattributes": (FILE, b"ext/sub export-ignore\n"),
            "main.txt": (FILE, b"main\n"),
        },
        gitlinks={"ext/sub": ABSENT_COMMIT},
    )

    members = read_archive(top, top_commit, "zrythm-test/")

    assert names(members) == [
        "zrythm-test",
        "zrythm-test/.gitattributes",
        "zrythm-test/ext",
        "zrythm-test/main.txt",
    ]


def test_leaves_out_submodule_below_directory_with_export_ignore(tmp_path):
    kept = make_repo(tmp_path / "super/ext/kept/sub")
    kept_commit = commit(kept, {"file.txt": (FILE, b"kept\n")})
    top = make_repo(tmp_path / "super")
    top_commit = commit(
        top,
        {".gitattributes": (FILE, b"ext/ignored export-ignore\n")},
        gitlinks={"ext/ignored/sub": ABSENT_COMMIT, "ext/kept/sub": kept_commit},
    )

    members = read_archive(top, top_commit, "zrythm-test/")

    assert names(members) == [
        "zrythm-test",
        "zrythm-test/.gitattributes",
        "zrythm-test/ext",
        "zrythm-test/ext/kept",
        "zrythm-test/ext/kept/sub",
        "zrythm-test/ext/kept/sub/file.txt",
    ]


def test_fails_when_submodule_commit_is_missing(tmp_path):
    sub = make_repo(tmp_path / "super/ext/sub")
    commit(sub, {"sub.txt": (FILE, b"sub\n")})
    top = make_repo(tmp_path / "super")
    top_commit = commit(top, gitlinks={"ext/sub": ABSENT_COMMIT})

    with pytest.raises(ArchiveError) as excinfo:
        read_archive(top, top_commit)

    assert "submodule ext/sub" in str(excinfo.value)
    assert ABSENT_COMMIT in str(excinfo.value)


def test_fails_when_submodule_is_not_checked_out(tmp_path):
    elsewhere = make_repo(tmp_path / "elsewhere")
    orphan_commit = commit(elsewhere, {"a.txt": (FILE, b"a\n")})
    top = make_repo(tmp_path / "super")
    top_commit = commit(top, gitlinks={"ext/sub": orphan_commit})

    with pytest.raises(ArchiveError) as excinfo:
        read_archive(top, top_commit)

    assert "submodule ext/sub" in str(excinfo.value)
    assert orphan_commit in str(excinfo.value)


def test_fails_when_submodule_directory_is_not_a_checkout(tmp_path):
    top = make_repo(tmp_path / "super")
    # A clone without submodules leaves an empty directory in their place.
    (top / "ext" / "sub").mkdir(parents=True)
    own_commit = commit(top, {"a.txt": (FILE, b"a\n")})
    top_commit = commit(
        top, {"main.txt": (FILE, b"main\n")}, gitlinks={"ext/sub": own_commit}
    )

    with pytest.raises(ArchiveError) as excinfo:
        read_archive(top, top_commit)

    assert "submodule ext/sub" in str(excinfo.value)
    assert own_commit in str(excinfo.value)


def test_fails_on_unknown_tree(tmp_path):
    top = make_repo(tmp_path)

    with pytest.raises(ArchiveError, match="no-such-rev"):
        read_archive(top, "no-such-rev")


def test_adds_directories_after_the_tree_and_its_submodules(tmp_path):
    sub = make_repo(tmp_path / "super/ext/sub")
    sub_commit = commit(sub, {"sub.txt": (FILE, b"sub\n")})
    top = make_repo(tmp_path / "super")
    top_commit = commit(
        top, {"main.txt": (FILE, b"main\n")}, gitlinks={"ext/sub": sub_commit}
    )
    figures = make_files(
        tmp_path / "figures",
        {
            "b.png": b"b",
            "a/first.png": b"first",
            "a/second.png": b"second",
            "a/b/inner.png": b"inner",
        },
    )
    icons = make_files(tmp_path / "icons", {"icon.svg": b"<svg/>"})

    members = read_archive(
        top,
        top_commit,
        "zrythm-test/",
        [(figures, "doc/user/_static/img"), (icons, "doc/user/_static/icons")],
    )

    assert [name for name, _, _ in members] == [
        "zrythm-test",
        "zrythm-test/ext",
        "zrythm-test/ext/sub",
        "zrythm-test/main.txt",
        "zrythm-test/ext/sub/sub.txt",
        "zrythm-test/doc/user/_static/img",
        "zrythm-test/doc/user/_static/img/a",
        "zrythm-test/doc/user/_static/img/a/b",
        "zrythm-test/doc/user/_static/img/a/b/inner.png",
        "zrythm-test/doc/user/_static/img/a/first.png",
        "zrythm-test/doc/user/_static/img/a/second.png",
        "zrythm-test/doc/user/_static/img/b.png",
        "zrythm-test/doc/user/_static/icons",
        "zrythm-test/doc/user/_static/icons/icon.svg",
    ]
    assert {name: data for name, _, data in members if data is not None} == {
        "zrythm-test/main.txt": b"main\n",
        "zrythm-test/ext/sub/sub.txt": b"sub\n",
        "zrythm-test/doc/user/_static/img/a/b/inner.png": b"inner",
        "zrythm-test/doc/user/_static/img/a/first.png": b"first",
        "zrythm-test/doc/user/_static/img/a/second.png": b"second",
        "zrythm-test/doc/user/_static/img/b.png": b"b",
        "zrythm-test/doc/user/_static/icons/icon.svg": b"<svg/>",
    }
    commit_time = int(git(top, "log", "-1", "--format=%ct", top_commit))
    for name, member, _ in members:
        if "/_static/" in name:
            assert member.mtime == commit_time
            assert (member.uid, member.gid, member.uname, member.gname) == (
                0,
                0,
                "",
                "",
            )
            assert member.mode == (0o755 if member.isdir() else 0o644)


def test_adds_an_empty_directory_and_a_directory_without_a_prefix(tmp_path):
    top = make_repo(tmp_path)
    top_commit = commit(top, {"main.txt": (FILE, b"main\n")})
    figures = make_files(tmp_path / "figures", {"a.png": b"a"})
    (figures / "empty").mkdir()

    members = read_archive(top, top_commit, added_dirs=[(figures, "img")])

    assert [name for name, _, _ in members] == [
        "main.txt",
        "img",
        "img/a.png",
        "img/empty",
    ]


def test_adds_a_directory_next_to_the_files_of_a_directory_of_the_tree(tmp_path):
    top = make_repo(tmp_path)
    top_commit = commit(top, {"img/other.png": (FILE, b"other\n")})
    figures = make_files(tmp_path / "figures", {"a.png": b"a"})

    members = read_archive(top, top_commit, added_dirs=[(figures, "img")])

    assert names(members) == ["img", "img/a.png", "img/other.png"]
    assert {name: data for name, _, data in members if data is not None} == {
        "img/other.png": b"other\n",
        "img/a.png": b"a",
    }


def test_fails_when_added_directory_replaces_a_file_of_the_tree(tmp_path):
    top = make_repo(tmp_path)
    top_commit = commit(top, {"img/a.png": (FILE, b"tree\n")})
    figures = make_files(tmp_path / "figures", {"a.png": b"added"})

    with pytest.raises(ArchiveError) as excinfo:
        read_archive(top, top_commit, added_dirs=[(figures, "img")])

    assert "img/a.png" in str(excinfo.value)


def test_adds_a_directory_below_a_submodule(tmp_path):
    sub = make_repo(tmp_path / "super/ext/sub")
    sub_commit = commit(sub, {"sub.txt": (FILE, b"sub\n")})
    top = make_repo(tmp_path / "super")
    top_commit = commit(
        top, {"main.txt": (FILE, b"main\n")}, gitlinks={"ext/sub": sub_commit}
    )
    figures = make_files(tmp_path / "figures", {"a.png": b"added"})

    members = read_archive(top, top_commit, added_dirs=[(figures, "ext/sub/img")])

    assert names(members) == [
        "ext",
        "ext/sub",
        "ext/sub/img",
        "ext/sub/img/a.png",
        "ext/sub/sub.txt",
        "main.txt",
    ]


def test_fails_when_added_directory_replaces_a_file_of_a_submodule(tmp_path):
    sub = make_repo(tmp_path / "super/ext/sub")
    sub_commit = commit(sub, {"img/a.png": (FILE, b"sub\n")})
    top = make_repo(tmp_path / "super")
    top_commit = commit(
        top, {"main.txt": (FILE, b"main\n")}, gitlinks={"ext/sub": sub_commit}
    )
    figures = make_files(tmp_path / "figures", {"a.png": b"added"})

    with pytest.raises(ArchiveError) as excinfo:
        read_archive(top, top_commit, added_dirs=[(figures, "ext/sub/img")])

    assert "ext/sub/img/a.png" in str(excinfo.value)


def test_fails_when_destination_names_a_file_of_the_tree(tmp_path):
    top = make_repo(tmp_path)
    top_commit = commit(top, {"main.txt": (FILE, b"main\n")})
    figures = make_files(tmp_path / "figures", {"a.png": b"added"})

    with pytest.raises(ArchiveError) as excinfo:
        read_archive(top, top_commit, added_dirs=[(figures, "main.txt")])

    assert "main.txt" in str(excinfo.value)


def test_fails_when_destination_is_below_a_file_of_the_tree(tmp_path):
    top = make_repo(tmp_path)
    top_commit = commit(top, {"img": (FILE, b"file\n")})
    figures = make_files(tmp_path / "figures", {"a.png": b"added"})

    with pytest.raises(ArchiveError) as excinfo:
        read_archive(top, top_commit, added_dirs=[(figures, "img/sub")])

    assert "img/sub" in str(excinfo.value)


def test_fails_when_added_directory_is_below_a_file_of_the_tree(tmp_path):
    top = make_repo(tmp_path)
    top_commit = commit(top, {"img/sub": (FILE, b"file\n")})
    figures = make_files(tmp_path / "figures", {"sub/a.png": b"added"})

    with pytest.raises(ArchiveError) as excinfo:
        read_archive(top, top_commit, added_dirs=[(figures, "img")])

    assert "img/sub" in str(excinfo.value)


def test_fails_when_added_file_replaces_a_directory_of_the_tree(tmp_path):
    top = make_repo(tmp_path)
    top_commit = commit(top, {"img/a/other.png": (FILE, b"other\n")})
    figures = make_files(tmp_path / "figures", {"a": b"added"})

    with pytest.raises(ArchiveError) as excinfo:
        read_archive(top, top_commit, added_dirs=[(figures, "img")])

    assert "img/a" in str(excinfo.value)


def test_fails_when_added_directories_overlap(tmp_path):
    top = make_repo(tmp_path)
    top_commit = commit(top, {"main.txt": (FILE, b"main\n")})
    figures = make_files(tmp_path / "figures", {"a.png": b"first"})
    icons = make_files(tmp_path / "icons", {"a.png": b"second"})

    with pytest.raises(ArchiveError) as excinfo:
        read_archive(top, top_commit, added_dirs=[(figures, "img"), (icons, "img")])

    assert "img/a.png" in str(excinfo.value)


def test_fails_when_added_directory_is_missing(tmp_path):
    top = make_repo(tmp_path)
    top_commit = commit(top, {"main.txt": (FILE, b"main\n")})

    with pytest.raises(ArchiveError) as excinfo:
        read_archive(top, top_commit, added_dirs=[(tmp_path / "absent", "img")])

    assert "absent" in str(excinfo.value)


def test_fails_when_added_directory_holds_a_symbolic_link(tmp_path):
    top = make_repo(tmp_path)
    top_commit = commit(top, {"main.txt": (FILE, b"main\n")})
    figures = make_files(tmp_path / "figures", {"a.png": b"a"})
    (figures / "link.png").symlink_to(figures / "a.png")

    with pytest.raises(ArchiveError) as excinfo:
        read_archive(top, top_commit, added_dirs=[(figures, "img")])

    assert "link.png" in str(excinfo.value)


def test_fails_when_tree_is_not_a_commit_and_directories_are_added(tmp_path):
    top = make_repo(tmp_path)
    commit(top, {"main.txt": (FILE, b"main\n")})
    tree = git(top, "rev-parse", "HEAD^{tree}")
    figures = make_files(tmp_path / "figures", {"a.png": b"a"})

    with pytest.raises(ArchiveError) as excinfo:
        read_archive(top, tree, added_dirs=[(figures, "img")])

    assert "names no commit" in str(excinfo.value)


def test_cli_writes_the_tar_to_stdout(tmp_path):
    top = make_repo(tmp_path / "super")
    top_commit = commit(top, {"main.txt": (FILE, b"main\n")})

    result = subprocess.run(
        [sys.executable, str(SCRIPT), "--prefix=p/", top_commit],
        cwd=top,
        capture_output=True,
        check=True,
    )

    with tarfile.open(fileobj=io.BytesIO(result.stdout)) as archive:
        assert [(name, data) for name, _, data in members_of(archive)] == [
            ("p", None),
            ("p/main.txt", b"main\n"),
        ]


def test_cli_reports_errors_on_stderr_with_exit_code_1(tmp_path):
    top = make_repo(tmp_path)

    result = subprocess.run(
        [sys.executable, str(SCRIPT), "no-such-rev"],
        cwd=top,
        capture_output=True,
        check=False,
    )

    assert result.returncode == 1
    assert "error: git archive failed for no-such-rev" in result.stderr.decode()


def test_cli_adds_directories(tmp_path):
    top = make_repo(tmp_path / "super")
    top_commit = commit(top, {"main.txt": (FILE, b"main\n")})
    figures = make_files(tmp_path / "figures", {"a.png": b"a"})

    result = subprocess.run(
        [
            sys.executable,
            str(SCRIPT),
            "--prefix=p/",
            f"--add-dir={figures}=doc/img",
            top_commit,
        ],
        cwd=top,
        capture_output=True,
        check=True,
    )

    with tarfile.open(fileobj=io.BytesIO(result.stdout)) as archive:
        assert [(name, data) for name, _, data in members_of(archive)] == [
            ("p", None),
            ("p/main.txt", b"main\n"),
            ("p/doc/img", None),
            ("p/doc/img/a.png", b"a"),
        ]


@pytest.mark.parametrize(
    "value",
    [
        "figures",
        "figures=",
        "=img",
        "figures=/img",
        "figures=../img",
        "figures=a/../../img",
    ],
)
def test_cli_rejects_added_directory_outside_the_archive(tmp_path, value):
    result = subprocess.run(
        [sys.executable, str(SCRIPT), f"--add-dir={value}", "HEAD"],
        cwd=tmp_path,
        capture_output=True,
        check=False,
    )

    assert result.returncode == 2
    assert b"--add-dir must be SOURCE_DIR=DEST_PATH" in result.stderr


def test_cli_rejects_prefix_without_trailing_slash(tmp_path):
    result = subprocess.run(
        [sys.executable, str(SCRIPT), "--prefix=p", "HEAD"],
        cwd=tmp_path,
        capture_output=True,
        check=False,
    )

    assert result.returncode == 2
    assert b"--prefix must end with '/'" in result.stderr
