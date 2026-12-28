# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from check_qmllint import TEST_FILES_PREFIX, THRESHOLDS, check, filter_findings, main

SOURCES_PREFIX = "src/frontends/gui/qml/"


def warning(path, msg="something"):
    return f"Warning: {path}:1:1: {msg} [unqualified]\n"


def error(path, msg="bad"):
    return f"Error: {path}:2:2: {msg} [missing-type]\n"


def source_warning():
    return warning(SOURCES_PREFIX + "Foo.qml")


def qml_test_file_warning():
    return warning(TEST_FILES_PREFIX + "tst_Foo.qml")


def count_by_severity(findings):
    warnings = sum(1 for line in findings if line.startswith("Warning: "))
    errors = sum(1 for line in findings if line.startswith("Error: "))
    return warnings, errors


def test_counts_warnings_and_errors_ignores_other_lines():
    lines = [
        source_warning(),
        error(SOURCES_PREFIX + "Bar.qml"),
        "Info: some hint\n",
        "  text: binding detail\n",
    ]
    assert count_by_severity(filter_findings(lines, SOURCES_PREFIX)) == (1, 1)


def test_path_prefix_filters_other_paths():
    lines = [
        source_warning(),
        warning("src/other/Foo.qml"),
        error("elsewhere/Bar.qml"),
    ]
    assert count_by_severity(filter_findings(lines, SOURCES_PREFIX)) == (1, 0)


def test_each_path_prefix_of_the_thresholds_counts_only_its_own_findings():
    lines = [source_warning(), qml_test_file_warning()]
    assert filter_findings(lines, SOURCES_PREFIX) == [source_warning()]
    assert filter_findings(lines, TEST_FILES_PREFIX) == [qml_test_file_warning()]


def test_excludes_zrythm_style_module():
    lines = [warning(SOURCES_PREFIX + "ZrythmStyle/Foo.qml")]
    assert filter_findings(lines, SOURCES_PREFIX) == []


def test_excludes_known_false_positives():
    lines = [
        warning(SOURCES_PREFIX + "Foo.qml", 'Member "x" not found on type "QObject"'),
        warning(SOURCES_PREFIX + "Foo.qml", 'Member "y" not found on type "QQuickItem"'),
        warning(SOURCES_PREFIX + "Foo.qml", 'Type "QColor" of property "color" not found'),
    ]
    assert filter_findings(lines, SOURCES_PREFIX) == []


def test_check_reports_the_counts_against_the_thresholds():
    report, failed = check([source_warning()], SOURCES_PREFIX, 1, 0)
    assert report == [
        f"QML lint findings under {SOURCES_PREFIX}: 1 warnings, 0 errors "
        f"(thresholds 1, 0)"
    ]
    assert failed is False


def test_check_fails_over_the_warning_threshold_and_over_the_error_threshold():
    report, failed = check([source_warning(), error(SOURCES_PREFIX + "Bar.qml")], SOURCES_PREFIX, 0, 0)
    assert failed is True
    assert (
        f"Error: QML lint warning count under {SOURCES_PREFIX} (1) exceeds the "
        f"threshold (0)" in report
    )
    assert (
        f"Error: QML lint error count under {SOURCES_PREFIX} (1) exceeds the "
        f"threshold (0)" in report
    )


def write_log(tmp_path, text):
    log = tmp_path / "qmllint_output.txt"
    log.write_text(text)
    return str(log)


def test_main_passes_at_or_under_the_thresholds_of_every_path_prefix(tmp_path, capsys):
    test_warnings, test_errors = THRESHOLDS[TEST_FILES_PREFIX]
    log = write_log(
        tmp_path,
        qml_test_file_warning() * test_warnings + error(TEST_FILES_PREFIX + "tst_Bar.qml") * test_errors,
    )
    assert main([str(log)]) == 0
    out = capsys.readouterr().out
    assert (
        f"QML lint findings under {SOURCES_PREFIX}: 0 warnings, 0 errors "
        f"(thresholds 0, 0)" in out
    )
    assert (
        f"QML lint findings under {TEST_FILES_PREFIX}: {test_warnings} warnings, "
        f"{test_errors} errors (thresholds {test_warnings}, {test_errors})" in out
    )
    assert "QML lint check passed" in out


def test_main_fails_when_the_sources_exceed_their_thresholds(tmp_path, capsys):
    log = write_log(tmp_path, source_warning())
    assert main([str(log)]) == 1
    out = capsys.readouterr().out
    assert f"QML lint findings under {SOURCES_PREFIX}: 1 warnings, 0 errors" in out
    assert "exceeds the threshold" in out
    assert "QML lint check passed" not in out


def test_main_fails_when_the_test_files_exceed_their_thresholds(tmp_path, capsys):
    test_warnings, _ = THRESHOLDS[TEST_FILES_PREFIX]
    log = write_log(tmp_path, qml_test_file_warning() * (test_warnings + 1))
    assert main([str(log)]) == 1
    out = capsys.readouterr().out
    assert f"QML lint warning count under {TEST_FILES_PREFIX}" in out
    assert f"exceeds the threshold ({test_warnings})" in out


def test_main_checks_one_path_prefix_with_the_thresholds_given_on_the_command_line(
    tmp_path, capsys
):
    log = write_log(tmp_path, source_warning() + qml_test_file_warning())
    assert main([str(log), "--path-prefix", SOURCES_PREFIX, "--max-warnings", "1"]) == 0
    out = capsys.readouterr().out
    assert f"QML lint findings under {SOURCES_PREFIX}: 1 warnings, 0 errors" in out
    assert TEST_FILES_PREFIX not in out


def test_main_refuses_thresholds_without_a_path_prefix(tmp_path):
    log = write_log(tmp_path, "")
    with pytest.raises(SystemExit) as exit_info:
        main([str(log), "--max-warnings", "1"])
    assert exit_info.value.code == 2


def test_main_reads_stdin(monkeypatch, capsys):
    monkeypatch.setattr(
        "sys.stdin",
        type("Stdin", (), {"readlines": lambda self: [source_warning()]})(),
    )
    assert main(["-", "--path-prefix", SOURCES_PREFIX, "--max-warnings", "1"]) == 0
    out = capsys.readouterr().out
    assert f"QML lint findings under {SOURCES_PREFIX}: 1 warnings, 0 errors" in out


def test_main_empty_input_passes(tmp_path, capsys):
    log = write_log(tmp_path, "")
    assert main([str(log)]) == 0
    out = capsys.readouterr().out
    assert f"QML lint findings under {SOURCES_PREFIX}: 0 warnings, 0 errors" in out
    assert "QML lint check passed" in out
