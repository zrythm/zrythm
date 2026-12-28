#!/usr/bin/env python3
# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

"""Fail if qmllint finding counts go up.

Parses qmllint output, filters out known false positives, and compares
the remaining warning and error counts under each path prefix of
THRESHOLDS against thresholds that only get lowered as findings are
fixed. Exit code 1 when a count exceeds its threshold.

Run in CI after building the all_qmllint target. Lower a threshold as
findings get fixed; raise one only when a change intentionally trades
one finding for another.
"""

import argparse
import sys

# Known false positives and separately-tracked findings, excluded from
# the counts.
EXCLUDED_PATTERNS = (
    "ZrythmStyle",  # linted by its own target with its own baseline
    'not found on type "QObject"',
    'not found on type "QQuickItem"',
    'Type "QColor" of property "color" not found',
)

# Path prefixes of the files whose findings are counted.
SOURCES_PREFIX = "src/frontends/gui/qml/"
# The QML test files, which the lint target of the test module reports.
TEST_FILES_PREFIX = "tests/unit/frontends/gui/qml/"

# Thresholds of the findings under each path prefix, as (warnings,
# errors).
THRESHOLDS = {
    SOURCES_PREFIX: (0, 0),
    TEST_FILES_PREFIX: (266, 38),
}


def filter_findings(lines, path_prefix):
    """Return the Warning/Error lines under path_prefix, minus exclusions."""
    matched = []
    for line in lines:
        if not (line.startswith("Warning: ") or line.startswith("Error: ")):
            continue
        if path_prefix and path_prefix not in line:
            continue
        if any(pattern in line for pattern in EXCLUDED_PATTERNS):
            continue
        matched.append(line)
    return matched


def check(lines, path_prefix, max_warnings, max_errors):
    """Count the findings under path_prefix against their thresholds.

    Returns the report lines, and whether a count exceeds its threshold.
    """
    findings = filter_findings(lines, path_prefix)
    warning_count = sum(1 for line in findings if line.startswith("Warning: "))
    error_count = sum(1 for line in findings if line.startswith("Error: "))

    report = [
        f"QML lint findings under {path_prefix}: {warning_count} warnings, "
        f"{error_count} errors (thresholds {max_warnings}, {max_errors})"
    ]
    failed = False
    if warning_count > max_warnings:
        report.append(
            f"Error: QML lint warning count under {path_prefix} ({warning_count}) "
            f"exceeds the threshold ({max_warnings})"
        )
        failed = True
    if error_count > max_errors:
        report.append(
            f"Error: QML lint error count under {path_prefix} ({error_count}) "
            f"exceeds the threshold ({max_errors})"
        )
        failed = True
    return report, failed


def main(argv=None):
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("output_file", help="qmllint output file, or - for stdin")
    parser.add_argument(
        "--path-prefix",
        help="count only the findings whose file is under this path; "
        "default: every path prefix that has a threshold",
    )
    parser.add_argument(
        "--max-warnings",
        type=int,
        help="threshold of the warning count; needs --path-prefix; "
        "default: the threshold of the path prefix",
    )
    parser.add_argument(
        "--max-errors",
        type=int,
        help="threshold of the error count; needs --path-prefix; "
        "default: the threshold of the path prefix",
    )
    args = parser.parse_args(argv)

    path_prefixes = [args.path_prefix] if args.path_prefix else list(THRESHOLDS)
    has_override = args.max_warnings is not None or args.max_errors is not None
    if args.path_prefix is None and has_override:
        parser.error("--max-warnings and --max-errors need --path-prefix")

    if args.output_file == "-":
        lines = sys.stdin.readlines()
    else:
        with open(args.output_file, encoding="utf-8") as f:
            lines = f.readlines()

    report = []
    failed = False
    for path_prefix in path_prefixes:
        default_warnings, default_errors = THRESHOLDS.get(path_prefix, (0, 0))
        max_warnings = (
            args.max_warnings if args.max_warnings is not None else default_warnings
        )
        max_errors = (
            args.max_errors if args.max_errors is not None else default_errors
        )
        prefix_report, prefix_failed = check(
            lines, path_prefix, max_warnings, max_errors
        )
        report += prefix_report
        failed = failed or prefix_failed

    for line in report:
        print(line)
    if failed:
        return 1
    print("QML lint check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
