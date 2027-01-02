<!---
SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
SPDX-License-Identifier: FSFAP
-->

# Zrythm - AI Agent Guide

This document provides essential coding guidelines for AI agents working with the Zrythm digital audio workstation project.

## Quick Reference

### Building

```bash
# Build (assumes conanbuild/Debug is already configured)
cmake --build conanbuild/Debug --config Debug

# Binary location: conanbuild/Debug/products/bin/zrythm
# The host without a display is zrythm-headless in the same directory. It
# takes the project options of the GUI and needs one of them, and it quits
# by --quit-after-startup, at the end of --script, or through app.quit
```

### Testing

**IMPORTANT:** Always use `ctest --test-dir conanbuild/Debug` rather than `cd conanbuild/Debug && ctest`. The `--test-dir` flag allows running tests from any directory without changing the working directory.

**Run tests the way CI runs them** (`.gitlab-ci.yml`): source the Conan run environment of the build directory before `ctest` or a test binary. It sets the sanitizer options, `QV4_FORCE_INTERPRETER=1` and the library and plugin paths of the build. Without it a run can end with a leak report or with another exit status, and the failure points the wrong way.

**QML tests always run with the offscreen platform plugin.** Qt Quick Test shows a window for each test file and waits until the window is exposed. A headless session never exposes the window, and the run hangs until the timeout. Under a desktop window manager the window-dependent cases fail. CTest registers `zrythm_frontends_gui_qml_unit_tests` with `-platform offscreen`. A direct run of that binary needs the same argument.

```bash
# Run all tests via CTest
source conanbuild/Debug/generators/conanrun.sh && ctest --test-dir conanbuild/Debug --output-on-failure -j$(nproc)

# Run specific tests by pattern (uses regex matching on test names)
# Test names follow the pattern: TestClassName.TestMethodName
source conanbuild/Debug/generators/conanrun.sh && ctest --test-dir conanbuild/Debug -R "ProjectSerializationTest" --output-on-failure
source conanbuild/Debug/generators/conanrun.sh && ctest --test-dir conanbuild/Debug -R "ProjectLoaderTest" --output-on-failure
source conanbuild/Debug/generators/conanrun.sh && ctest --test-dir conanbuild/Debug -R "TransportControllerTest" --output-on-failure
source conanbuild/Debug/generators/conanrun.sh && ctest --test-dir conanbuild/Debug -R "zrythm_e2e_tests" --output-on-failure

# List all available tests to see test names
ctest --test-dir conanbuild/Debug -N

# Run specific test binary directly (used when we want to run the full module test suite)
source conanbuild/Debug/generators/conanrun.sh && ./conanbuild/Debug/products/bin/zrythm_dsp_unit_tests

# Run specific test case with filter
source conanbuild/Debug/generators/conanrun.sh && ./conanbuild/Debug/products/bin/zrythm_dsp_unit_tests --gtest_filter=TempoMapTest.testCaseName

# Run the QML tests directly (they always need the offscreen platform)
source conanbuild/Debug/generators/conanrun.sh && ./conanbuild/Debug/products/bin/zrythm_frontends_gui_qml_unit_tests -platform offscreen
```

When investigating a test failure, run the failing test alone with `--output-on-failure` and **do not clip the output** — the full output (including ASan stack traces, assertion messages, and gtest logs) is often needed to diagnose the root cause. Use `-R "<TestName>"` to isolate a single test.

**Prefer batch-mode scripted GDB for debugging over adding temporary printfs.** Breakpoint command lists log values and auto-continue, giving you printf-style tracing without modifying code or rebuilding, and without an interactive session. Write a small script and run it with `gdb -batch -x`:

```gdb
# /tmp/trace.gdb
set pagination off
break some_file.cpp:64
commands
silent
printf "raw_state.size() = %d\n", raw_state.size()
continue
end
run
```

```bash
gdb -batch -x /tmp/trace.gdb --args ./conanbuild/Debug/products/bin/zrythm_integration_tests --gtest_filter=SomeTest
```

Tips: under ASan/LSan, set `ASAN_OPTIONS=detect_leaks=0 LSAN_OPTIONS=detect_leaks=0` (LSan aborts under ptrace). Method calls are often inlined in Debug builds and can't be evaluated in `printf`/`call` — break on each `return`/branch line instead to determine which path executes, use `dump binary memory <file> <start> <end>` to capture buffers, and use `catch throw` with `bt` to find where an exception originates. GDB also has `dprintf` (dynamic printf) for simple print-and-continue cases.

**All tests are assumed to pass at each commit.** If a test fails after uncommitted changes, it is almost always those changes' fault — do not waste time checking whether the test was already broken.

```bash
ctest --test-dir conanbuild/Debug -R "TestName" --output-on-failure
```

### Test Binary Target Names

Test binary targets follow a strict naming convention. **Do not guess target names** — derive them from the pattern:

- **Unit tests**: `zrythm_<path_with_underscores>_unit_tests` — where `<path_with_underscores>` is the directory path under `tests/unit/` with `/` replaced by `_` (e.g., `tests/unit/structure/tracks/` → `zrythm_structure_tracks_unit_tests`)
- **Benchmarks**: `zrythm_<path_with_underscores>_benchmarks` (same pattern, under `tests/benchmarks/`)
- **Integration tests**: `zrythm_integration_tests`
- **End-to-end tests**: `zrythm_e2e_tests` (start the application as a subprocess)

When unsure, list all targets with: `ctest --test-dir conanbuild/Debug -N`

### Packaging

For testing changes in packaged builds:

```bash
cpack -G AppImage -C Debug -B conanbuild/Debug
# Output: conanbuild/Debug/Zrythm-<version>-Linux.AppImage
```

### Code Quality

```bash
# Format code
clang-format -i src/file.cpp

# Run pre-commit hooks
pre-commit run --all-files

# Run clang-tidy on all sources (the build directory must be configured
# with -DZRYTHM_UNITY_BUILD=OFF)
python3 tools/run_clang_tidy.py

# Run clang-tidy on the sources changed since master, including
# uncommitted changes
python3 tools/run_clang_tidy.py --changed-since master

# Run QML linting (auto-generated by qt_add_qml_module; all QML modules)
# Use this instead of plain `qmllint` calls
cmake --build conanbuild/Debug --target all_qmllint -- -k 0

# Lint a single QML module (faster while iterating)
cmake --build conanbuild/Debug --target zrythm_style_qmllint
```

**Checking C++ changes with clang-tidy:** `tools/run_clang_tidy.py` runs one clang-tidy process per source file on the sources that the build directory compiles. The build directory only needs to be configured, with `-DZRYTHM_UNITY_BUILD=OFF`. The script exits with status 1 when clang-tidy reports an error in a source file or in a header that the file includes. The checks that count as errors are the `WarningsAsErrors` list in `.clang-tidy`; the other findings are printed as warnings. Each file takes its checks from the closest `.clang-tidy` file: the one in the repository root, or `tests/.clang-tidy` for a file under `tests/`, which turns off `cppcoreguidelines-avoid-magic-numbers` and keeps assertion macros out of the complexity count. The checks of a file apply to the headers it includes, so a header under `src/` is checked without the magic number check when a test includes it. A header named with `--files` takes the checks of the `.clang-tidy` file closest to the header. `--changed-since REVISION` limits the run to the sources that differ from REVISION, committed or not, so a changed header is checked only through a changed source file that includes it. `--files PATH ...` names sources and headers; a header is checked with the compile command of the first compiled source that includes it, directly or through other headers, and the report holds the findings of the header only. `--fix` applies the fixes of the checks that count as errors, formats the changed files with clang-format, and then checks the result. `--dry-run` prints the sources that a run would check.

**Tests of the tool scripts:** the pytest tests of the scripts under `tools/` live in `tools/tests/`, as `test_<script>.py`. CI runs them in the `check:tools` job with `python3 -m pytest tools/tests -q`. Run them after a change to a script, and change the test of the script in the same change.

**Checking QML changes against CI:** the `all_qmllint` build target exits nonzero when a module has a lint error, and it prints the findings of every module. `-- -k 0` keeps ninja going after a failed lint target, so that the output is complete. The pass/fail gate is `tools/check_qmllint.py`, which filters known false positives and enforces warning/error thresholds that only go down. Write the output to a file and search the file; printing it in full is long, and `head` or `tail` drops findings. Run exactly what CI runs (`.gitlab-ci.yml` `check:qmllint` job):

```bash
(cmake --build conanbuild/Debug --config Debug --target all_qmllint -- -k 0 2>&1 || true) > /tmp/qmllint_output.txt
python3 tools/check_qmllint.py /tmp/qmllint_output.txt   # exit 1 = over threshold
```

`tools/check_qmllint.py` enforces the warning and error thresholds of each path prefix in its `THRESHOLDS` table: 0 warnings and 0 errors under `src/frontends/gui/qml/`, and the current counts for the QML test files, which the lint target of the test module reports.

Judge your own changes by grepping the captured output for your file paths — the target's exit code and raw warning counts are not the gate (some findings are known false positives the script excludes). When a change fixes findings, lower the thresholds in the table; raising a threshold requires an explicit justification in the changeset.

QML module resolution for `qmllint`/`qmlls` is wired in the root `CMakeLists.txt`: the Qt CanvasPainter module ships without QML type info, so a supplemental module description lives under `src/frontends/gui/qml/typeinfo/CanvasPainter/` and is copied into the build's `qml/` import root, which is registered as an additional Qt package prefix. `.qmlls.ini` files are generated next to each QML module (gitignored) so the QML language server resolves project types from the build directory.

---

## Project Overview

Zrythm is a highly automated and intuitive digital audio workstation (DAW) written in C++23 using Qt/QML and JUCE. It's free software tailored for both professionals and beginners.

**Key Technologies:**
- **Language**: C++23
- **UI Framework**: Qt6 (QML/QuickControls2)
- **Audio Framework**: JUCE 8

### Project Structure

```
zrythm/
├── src/                 # Main source code
│   ├── main.cpp        # Application entry point
│   ├── frontends/      # Frontends (gui/ holds the Qt/QML user interface; headless/ holds the host without a display)
│   ├── dsp/            # Digital signal processing and core audio engine
│   ├── plugins/        # Audio plugin hosting-related code
│   ├── structure/      # Project building blocks (tracks, objects, etc.)
│   └── utils/          # Utility functions
├── ext/                # Vendored dependencies
├── tests/              # Tests (only unit/, integration/, e2e/ and benchmarks/ are active; other directories are legacy unused code kept for reference)
│   └── unit/           # Unit tests location
├── data/               # Application data (themes, samples, etc.)
└── i18n/               # Internationalization files
```

### Dependencies

Zrythm uses CPM (CMake Package Manager) for dependency management. Key dependencies include:
- **JUCE**: Audio framework
- **Qt6**: GUI framework (requires a recent version — see `CMakeLists.txt` for the minimum)
- **spdlog**: Logging
- **fmt**: String formatting
- **nlohmann_json**: JSON parsing
- **rubberband**: Audio time-stretching
- **googletest**: Testing framework
- **googlebenchmark**: Benchmarking framework
- **au**: Type-safe units

Dependencies follow a three-tier hierarchy — try the first tier before falling back to the next:

1. **Conan (primary)** — declared in [`conanfile.py`](conanfile.py) (`requirements()` / `build_requirements()` / `test_requires()`), generated into CMake via `CMakeDeps`, and consumed with `find_package(...)`. This covers most deps: `qt`, `fmt`, `spdlog`, `nlohmann_json`, `libsndfile`, `boost`, `au`, `onetbb`, `tracy`, `gtest`, `benchmark`, etc. The lockfile is [`conan.lock`](conan.lock); profiles live in [`conan/profiles/`](conan/profiles).
2. **CPM (fallback for what Conan doesn't package)** — declared in [`package-lock.cmake`](package-lock.cmake) via `CPMDeclarePackage(...)` (pin a `GIT_TAG`; pass cache entries via `OPTIONS`; usually `SYSTEM YES` + `EXCLUDE_FROM_ALL YES`), then fetched explicitly with `CPMGetPackage(<name>)` in the root `CMakeLists.txt`. Note `CPMAddPackage` is never used. Currently only `clap`, `clap-helpers`, `vst3sdk`, and `farbot` go through CPM; the package-lock also mirrors several Conan deps as documentation, but they never fetch because Conan's `find_package` resolves first. Packages are cached under `.cache/CPM/` (safe to delete, will re-fetch); read their sources from there when needed (e.g. JUCE: `.cache/CPM/juce/<hash>/modules/...`).
3. **Full vendoring ([`ext/`](ext/))** — third-party trees copied in-tree (e.g. `soxr`, `rubberband`, `kissfft`, `zita-resampler`, `qm-dsp`), wired via `add_subdirectory(ext)`. Before adding a dep to Conan or CPM, check whether it (or an equivalent) is already vendored here. Vendored trees are excluded from clang-format (`.clang-format-ignore`) and have their licensing declared in [`REUSE.toml`](REUSE.toml).

To add a dependency: add it to `conanfile.py` and consume via `find_package`; if it's not available in Conan, add a `CPMDeclarePackage` block to [`package-lock.cmake`](package-lock.cmake) plus a matching `CPMGetPackage(<name>)` in `CMakeLists.txt`; only vendor into `ext/` as a last resort.

### Patching Conan Recipes (the `zrythm_fixes` fork)

Some Conan recipes carry local patches in the [`ext/conan-center-index`](ext/conan-center-index) submodule (the [`zrythm_fixes`](https://gitlab.zrythm.org/zrythm/conan-center-index/-/tree/zrythm_fixes) branch of our conan-center-index fork, e.g. `qt` and the lilv chain). To change one:

1. Commit the recipe change on the fork's `zrythm_fixes` branch and push it
2. Update the submodule pointer in this repo
3. Run `python3 tools/export_conan_recipes.py`
4. Run `./tools/regen_conan_lockfile.sh` to regenerate `conan.lock`

### Build System Notes

- **Binary Output**: `conanbuild/Debug/products/bin/`
- **Tests**: Enable with `-DZRYTHM_TESTS=ON`, `-DZRYTHM_BENCHMARKS=ON`, or `-DZRYTHM_QML_TESTS=ON` during CMake configuration
- **Working Directory**: Never use `cd` for build/test commands; pass the build directory as an argument (e.g., `cmake --build conanbuild/Debug`, `ctest --test-dir conanbuild/Debug`)
- **Headers generated at build time**: a header that a custom command generates must be listed in the `generate_headers` target of the root `CMakeLists.txt`. `tools/run_clang_tidy.py` builds that target, so a configured build directory is enough for clang-tidy.
- **AUTOMOC cache staleness**: When adding a new header containing `Q_OBJECT`/`Q_GADGET`/`QML_ELEMENT`, CMake's AUTOMOC may fail to pick it up even after reconfiguring, producing linker errors like `undefined symbol: ...::staticMetaObject` or `vtable for ...`. Fix by deleting the affected target's autogen directories and reconfiguring. For the GUI library:
  ```bash
  rm -rf conanbuild/Debug/src/zrythm_frontends_gui_lib_autogen \
         conanbuild/Debug/src/CMakeFiles/zrythm_frontends_gui_lib.dir/zrythm_frontends_gui_lib_autogen
  cmake --preset default
  ```
  The same pattern applies to other targets — substitute the target name in the paths.

---

## Git & CI

### Git Workflow

- **Repository**: This project uses a self-hosted GitLab instance at https://gitlab.zrythm.org/zrythm/zrythm
- Commit messages follow [doc/dev/commit_messages.md](doc/dev/commit_messages.md): subject and body style, the required `Signed-off-by:` DCO sign-off (`git commit -s`), and trailers (`Fixes #N`, `Implements #N`, `GitLab-Work-Item: #N`)
- See [CONTRIBUTING.md](CONTRIBUTING.md) for DCO details
- See [AI_POLICY.md](doc/dev/AI_POLICY.md) for `Assisted-by:` trailers, which must be included in commit messages
- Main branch: `master`, PR target: `master`
- Note: This branch is under major refactoring (see README.md warning)
- **Release notes / change summaries:** When summarizing changes between releases or writing release notes/announcement posts, read [CHANGELOG.md](CHANGELOG.md) first — it is the curated, grouped source of truth — and follow the writing rules in [doc/dev/release_notes.md](doc/dev/release_notes.md). Use `git log` only to fill in gaps, since the raw log includes noise (translation merges, formatting, etc.)
- **Never add CHANGELOG.md entries when finishing a task or changeset.** Changelog entries are collected in one pass right before a release; only edit CHANGELOG.md when explicitly asked to prepare release notes
- **`Fixed`/`Changed` changelog entries must describe behavior that shipped in the previous release:** a bug introduced and fixed within the same unreleased cycle never affected users, so it must not appear under `Fixed` (fold it into the `Added`/`Changed` entry for that feature instead). When in doubt, verify the fixed code existed at the previous release tag (e.g. `git show v<previous-tag>:<file>` or `git tag --contains <commit>`)

### GitLab Interaction

Use the `glab` CLI tool to interact with the self-hosted GitLab instance. Always pass the instance explicitly: repo-scoped commands take the full repository URL via `-R`, and `glab api` (which has no `-R` flag) takes `--hostname gitlab.zrythm.org`:

```bash
# CI/CD
# Note: use 'trace' instead of 'view' - 'view' requires a TTY
# IMPORTANT: job traces are re-downloaded on every fetch. When analyzing a trace,
# save it to a local file ONCE (e.g. `glab ci trace <job-id> ... > /tmp/trace.log`)
# and grep/read that file afterwards - do not re-run trace for each search.
glab ci trace <job-id> -R https://gitlab.zrythm.org/zrythm/zrythm  # Get job logs (write to a file for large outputs, see above)
glab ci list -R https://gitlab.zrythm.org/zrythm/zrythm            # List recent pipelines
glab ci get -b <branch> -R https://gitlab.zrythm.org/zrythm/zrythm # Get pipeline details (SHA, jobs) for a branch
glab ci get -p <pipeline-id> -R https://gitlab.zrythm.org/zrythm/zrythm  # Get pipeline details by ID
glab ci get -p <pipeline-id> -s failed -d -R https://gitlab.zrythm.org/zrythm/zrythm  # Failed jobs with details (failure reason, duration, URL)

# Issues
glab issue view <id> -R https://gitlab.zrythm.org/zrythm/zrythm    # View issue details
glab issue close <id> -R https://gitlab.zrythm.org/zrythm/zrythm   # Close an issue
glab issue note <id> -R https://gitlab.zrythm.org/zrythm/zrythm -m "comment"  # Add comment to issue
glab issue update <id> -R https://gitlab.zrythm.org/zrythm/zrythm --label "label-name"  # Add label to issue

# Raw REST API for endpoints without a dedicated command (glab api has no -R flag: pass --hostname)
glab api --hostname gitlab.zrythm.org "projects/zrythm%2Fzrythm/<endpoint>"
```

---

## Architecture Documentation

Zrythm has comprehensive architecture documentation in the [`doc/dev/`](doc/dev/) directory. Key architectural systems include:

### Undo/Redo System
- **Location**: [`doc/dev/undo_system.md`](doc/dev/undo_system.md)
- **Purpose**: The undo history of a project: commands, macros and transactions, revisions, journal and the cooperation with the audio engine
- **Key Components**: `commands::Command`, `UndoStack`, `TransactionTracker`, `OperationContext`
- **Pattern**: An Edit operation pushes commands through `OperationContext` → `UndoStack` runs them with the cooperation of the engine → the model changes

### Object Selection System
- **Location**: [`doc/dev/object_selection_system.md`](doc/dev/object_selection_system.md)
- **Purpose**: Unified selection system for arranger objects (clips, markers, notes, automation points)
- **Key Components**: UnifiedProxyModel, SelectionTracker, SelectionSource, ArrangerObjectController
- **Integration**: Bridges C++ models with QML views through Qt's ItemSelectionModel

### Playback Cache Architecture
- **Location**: [`doc/dev/playback_cache_architecture.md`](doc/dev/playback_cache_architecture.md)
- **Purpose**: Thread-safe caching of track events for real-time playback
- **Key Components**: PlaybackCacheScheduler, MidiPlaybackCache, PlaybackCacheBuilder
- **Real-time Safety**: Uses farbot::RealtimeObject for atomic cache swapping

### Clipboard System
- **Location**: [`doc/dev/clipboard_system.md`](doc/dev/clipboard_system.md)
- **Purpose**: Type-tagged copy/cut/paste/duplicate for arranger objects, tracks and plugins over the project registry, with OS-clipboard bridging for cross-project/cross-instance paste
- **Key Components**: `Clipboard` (service + OS bridge), `ClipboardPayload` (closure snapshot, UUID remap, import), per-family selection operators, `ViewContext` (focus-routed QML dispatch of clipboard + delete)
- **Integration**: All inter-object references serialize as bare UUID strings; paste validates before mutating and attaches imported roots with undoable commands using owner handles

### Writing Documentation

When editing or creating [developer documentation](doc/dev/), focus on high level concepts, utilizing mermaid diagrams where possible, instead of concrete code. Only include actual code where you think it's appropriate.

### Additional Documentation

- [DESIGN.md](DESIGN.md): UI design system specification (DESIGN.md format, machine-readable tokens + rationale)
- [debugging.md](doc/dev/debugging.md): Debugging techniques and tips
- [operations_api.md](doc/dev/operations_api.md): The operations API (kinds, declaring an operation, reports, expected revision, session hooks, selection scopes)
- [repo-management.md](doc/dev/repo-management.md): Repository management guidelines
- [versioning.md](doc/dev/versioning.md): Versioning policies
- [arranger_object_positions.md](doc/dev/arranger_object_positions.md): Position handling
- [project_serialization_flow.md](doc/dev/project_serialization_flow.md): Project save/load format
- [scenes_architecture.md](doc/dev/scenes_architecture.md): Scene system design
- [plugin_group_architecture.md](doc/dev/plugin_group_architecture.md): Plugin grouping
- [mcp_server.md](doc/dev/mcp_server.md): MCP server library architecture (layers, life cycle, protocol revisions, request flow, state and limits)
- [mcp_frontend.md](doc/dev/mcp_frontend.md): MCP frontend of a project session (service, worker, tools, tokens and grants, configuration, environment override)
- [scripting_frontend.md](doc/dev/scripting_frontend.md): Scripting frontend (script surface, expected revision, interruption)
- [visual_testing.md](doc/dev/visual_testing.md): Visual tests of the QML controls (paint contracts, golden images, capture rules)

---

## Code Guidelines

### General

- **Never assume our own code is immutable.** This is our codebase — we can and should modify any part of it (including base classes, utility types, build config, existing APIs) when it leads to a better design. When a constraint in existing code blocks the ideal solution, propose changing the code rather than working around it. Do not rationalize why a workaround is necessary; offer to fix the root cause instead.
- **Fail fast, noisily, and at the source.** Validate external input (plugin callbacks, file data, user actions) at the boundary where it enters our code, and reject invalid conditions with a   visible error (warning log + refusal of the operation, or an assertion for contract violations). Do not clamp, coerce, or otherwise silently "fix" bad values deeper in the system — that masks bugs and makes them surface far from their cause.
- Use assertions for catching programmer bugs, and exceptions (or error/warning logs + refusals/early returns) for catching unsupported runtime input
- **Use the shared helpers in `src/utils/` before writing a new one.** `io_utils.h` covers files, directories and temporary files (`make_tmp_dir`, `make_tmp_file`, `try_remove`, `remove`, `set_file_contents`, `read_file_contents`), `utf8_string.h` covers path and string conversions, `user_directories.h` covers standard locations, and `views.h` covers range adaptors.
- **Always convert between string/path types through the `Utf8String` helpers** (`src/utils/utf8_string.h`): `Utf8String::from_path`/`to_path`, `from_qstring`/`to_qstring`, `from_juce_string`/`to_juce_string`, `from_utf8_encoded_string`, `.c_str()`. Never hand-roll conversions (`QString::toStdString`, `QString::fromStdString`, `std::filesystem::path::c_str()`, `path::u8string()`, etc.) — they break on Windows (wchar_t-based paths, `char8_t`) and bypass the guarantee that stored strings are valid UTF-8
- **Take the settings store, the data directory and the cache directory from `utils::UserDirectories`** (`src/utils/user_directories.h`). Never call `QStandardPaths::writableLocation()` or construct a `QSettings` anywhere else in `src/`. A unit test fails when either appears outside `src/utils/user_directories.cpp`
- **Prefer cross-platform APIs over per-platform code:** before writing `#ifdef` platform branches, look for a cross-platform API in our dependencies (JUCE, Qt and the C++ standard library cover most needs); use per-platform code only as a last resort
- **Prefer the cleanest correct approach over quick fixes.** Long-term good design and maintainability always outweigh temporary refactoring costs — take the time to refactor properly rather than layering workarounds on top of a flawed design.
- Follow the SOLID principles

### C++23

Zrythm makes extensive use of modern C++ features:
- Concepts and constraints
- Ranges and views

**C++ Code Guidelines:**
- Start function names with a verb; for a callback helper, use `call_when_...` (e.g. `call_when_job_ends()`)
- Name files after the domain concept they implement, not the mechanism (e.g. `plugin_instantiation.h`)
- Use standard algorithms (for example, `std::ranges::any_of`) instead of manual implementations
- Use `std::expected` for recoverable errors; `std::optional` only for absent values
- Prefer `std::jthread` over `std::thread`
- Use `ptr == nullptr` instead of `!ptr` when doing null checks
- Use `std::numbers` instead of macros for number constants like `M_PI`
- Use ranges and range-based for-loops instead of C-style for-loops
- Use `std::span` instead of array pointers and sizes; for read-only accessors returning a collection, return `std::span<const T>` (a lightweight view) rather than `const std::vector<T>&`, so callers can't mutate the contents and the interface isn't tied to a specific container type
- Prefer `std::string_view` over `const char *` where appropriate
- Fill a container from a range with a pipeline of `std::views::transform` and `std::views::filter` stages piped into `append_range`, so that each stage names one step; use `std::views::iota` to loop n times
- Use the adaptors in `src/utils/views.h` as pipeline stages: `utils::views::filter_null`, `utils::views::enumerate`, `utils::views::qobject_cast_to<T>` and `utils::views::qobject_cast_and_filter<T>`
- Use `_` as the name for unused loop variables (e.g., `for (const auto _ : std::views::iota (0, n))`)
- Avoid implicit conversions (`int` to `float`, `double` to `float`, etc.)
- Write C++ code assuming floating-point values are finite and NaNs cannot exist: optimized builds (`ZRYTHM_EXTRA_OPTIMIZATIONS`) compile with `-ffast-math` (which implies `-ffinite-math-only`), where the compiler assumes NaN and infinity never occur and folds away `std::isnan`/`std::isfinite`/`std::isinf` checks as well as negated range checks written to catch NaN. Never use NaN as a sentinel (use `std::optional`), do not write NaN or finiteness checks, use plain range checks (`x < min || x > max`), validate untrusted external inputs by type before converting to float, and do not write tests that pass NaN or assert `std::isnan`/`std::isfinite`/`std::isinf`
- Prefer `std::ranges::next` and `std::ranges::prev` over the legacy `std::next`/`std::prev` (and over adding/subtracting to iterators directly) — the `std::ranges::` versions work correctly on range-adaptor iterators where the legacy ones don't
- Prefer `std::erase_if` over `std::remove_if` + `erase()`
- Avoid variable shadowing: use descriptive prefixes (e.g., `project_foo` instead of `foo`) when local variables would shadow class members
- Give a lambda init-capture a name that differs from the variable it initializes from (e.g., `job_to_run = std::move (job)` instead of `job = std::move (job)`). The clang builds reject the latter with `-Wshadow-uncaptured-local`, and GCC does not report it.
- Use west const style for simple const qualifiers (e.g., `const int x`, not `int const x`)
- Use `auto` for type-deduced variable declarations where the type is obvious from the initializer (e.g., `const auto &changes = tracker.changes();`, `auto * port = ...`)
- Keep iterators and other non-raw-pointer values in plain `auto`, including `const auto it = std::ranges::find (...)`; `readability-qualified-auto` suggests `auto *`, but the Qt/MSVC debug iterators on Windows are class types, not pointers, so the `*` form breaks the build
- Use brace initialization for member initializers, with `{}` when the value is the type's default (e.g., `std::size_t count{};`, `QObject * owner_{};`, `std::atomic<bool> running_{ false };`)
- A default-constructed `std::optional` is empty, so its declaration carries no initializer, neither as a local nor as a member (e.g. `std::optional<std::string> title;`). Use `std::nullopt` for an absent return value (e.g. `return std::nullopt;`)
- Add `{}` to a member declaration only when it is needed, which is when the member would stay uninitialized without it (e.g. `std::size_t count{};`, `QObject * owner_{};`). A member of a class type with a default constructor gets no initializer (e.g. `std::string name;`, `std::optional<std::string> title;`, `std::vector<int> values;`)
- Prefer an immediately invoked lambda over a mutable variable pre-instantiated with a placeholder value and assigned inside a nested scope (e.g. `const auto status = [&] { std::lock_guard lock (m); return iface->work (...); } ();` instead of declaring `LV2_Worker_Status status = SUCCESS;` and assigning it in a brace block) — the result stays `const` and needs no dummy initializer
- Prefer pimpl (pointer to implementation) for non-trivial class members that don't need to be exposed in the header, to reduce include dependencies and improve compile times
- **Comment syntax**: a documentation comment is a `/** ... */` block above the declaration, in one of three forms: a single sentence on one line (`/** The analysis window of the stretch. */`), a single sentence that wraps (`/**` alone on the first line, ` * ` before each text line, ` */` alone on the last line), and a contract of several sentences with a summary (the same wrapped block, with `@brief ...` as its first line, followed by `@param` and `@return`). Every other comment is `//`. Do not write `///` or `///<`, also in a file that still holds them; convert leftover `///` comments in a comment-only commit
- API doc comments (Doxygen `@brief`, `@param`, `@return`) must describe the contract — what the function does, its parameters, return value, preconditions, and edge cases — not who calls it or why it was introduced. Mentioning specific callers (e.g. "exposed for use by X") couples the docs to internal architecture and goes stale when those callers change; design rationale belongs in commit messages or architecture docs, not the method's API comment
- When a class derives the same template twice (e.g. `TempoObjectManager` derives both `ArrangerObjectOwner<TempoObject>` and `ArrangerObjectOwner<TimeSignatureObject>`), member lookup is ambiguous. Disambiguate with explicit base-class scope resolution (e.g. `manager->structure::arrangement::ArrangerObjectOwner<...TempoObject>::get_sorted_children_view()`), not `static_cast`
- **Comments describe what, not why-not**: In code comments, state what the code or test does objectively. Do not narrate bug history, explain what a previous version did wrong, describe what must "not" happen, or reference specific third-party products as bug archaeology — commit messages and architecture docs are the right place for those; state durable constraints objectively instead (e.g., "latencyGet() is only allowed once activate() returns"). Test names follow the same rule: name them after the contract being verified, in a way that still makes sense when the motivating bug is long forgotten
- **Specs and reference docs state what, not why-not**: In DESIGN.md and other prescriptive documents, state the objective rule — mechanism, ownership, values, contracts — without justifying it against rejected alternatives or narrating how the current implementation falls short; those belong in commit messages, plan documents, and the code-gaps tracker
- Avoid jargon in code comments and test names where possible/reasonable — use plain, direct language (e.g., "X must fire when Y, or Z goes stale" instead of "the change relay is armed")
- Every code review (including triaging or applying an external review) must include an explicit comment pass: walk every comment and doc comment in the changed lines/new files and check them against the comment rules above (objective "what" statements, contract-only API docs, no caller coupling, plain language, concise). Fix violations directly and summarize what changed. Documentation and spec changes get the same pass against the spec-prose rules. Apply the same pass to my own changes before declaring work complete — do not wait to be asked

### Unit Safety

**Strong Unit Type Usage Guidelines:**
- Use strong types (`units::sample_t`, `units::precise_tick_t`, etc.) everywhere — including struct members, function parameters, and local variables. Never extract to raw `int64_t`/`double` when the operation can be done directly on the strong type
- Prefer `au` math functions (`abs`, `min`, `max`, `clamp`, etc.) over the `std` alternatives when the arguments are unit types. Use **unqualified** calls (e.g., `abs(q)`, not `au::abs(q)` or `std::abs(q.in(units::samples))`) — see [au math docs](https://aurora-opensource.github.io/au/main/reference/math/)
- Never write patterns like `std::abs(a.source_frame.in(units::samples) - a.output_frame.in(units::samples)) <= tol.in(units::samples)` — instead write `abs(a.source_frame - a.output_frame) <= tol`

### Audio Processing

**DSP Code Guidelines:**
- Use SIMD-optimized float range operations from [here](src/utils/dsp.h) where possible
- Prefer real-time safe operations (avoid allocations, mutexes or other blocking code in audio thread hot paths)
- Use JUCE audio and MIDI buffer classes where it makes sense
- Implement proper thread safety

**Realtime Safety (`[[clang::nonblocking]]`):**
- Functions annotated with `[[clang::nonblocking]]` are real-time-safe contexts. When RealtimeSanitizer (RTSan) is enabled via `-fsanitize=realtime`, Clang treats calls within these functions as real-time context and flags any blocking operations (malloc, mutex locks, etc.)
- Audio processing functions (like `process_impl()`) and their callees must never allocate, lock mutexes, or call blocking APIs
- If a function is marked `[[clang::nonblocking]]`, ALL code paths within it must be non-blocking — this is enforced by RTSan at runtime
- APIs intended for real-time (audio thread) use must be marked `noexcept [[clang::nonblocking]]` on the declaration

### Qt/QML Integration

**GUI Development:**
- Follow the design system defined in [DESIGN.md](DESIGN.md) (repo root) — the single source of truth for colors, typography, spacing, shapes, and component states. Its tokens are implemented in `src/frontends/gui/qml/ZrythmStyle/ZrythmTheme.qml`; consume those tokens or palette roles instead of hardcoding colors, fonts, or radii
- Use Qt6 QML for modern UI components
- Follow Qt coding conventions
- Use Qt's signal/slot system for event handling
- Implement proper model/view separation
- Use the following naming pattern for property declarations: `Q_PROPERTY (QString name READ name WRITE setName NOTIFY nameChanged)`
- Q_PROPERTY types must use fully qualified class names (e.g., `zrythm::dsp::ProcessorParameter *`, not `ProcessorParameter *`) — even for types declared in the same namespace or included via headers. Note: this only applies to Q_PROPERTY, not to Q_INVOKABLE (which can use local type aliases or unqualified names)
- The header that declares a `Q_PROPERTY` must include the full header of the property's type, also for a pointer property. moc registers every property type with the meta type system, and Qt 6.12 requires a complete type for that, so a forward declaration does not compile
- Enums exposed to QML through `Q_PROPERTY`, `Q_ENUM`, or `Q_ENUM_NS` must use C++'s default `int` underlying type. A narrow underlying type (e.g. `std::uint8_t`) makes AOT-compiled QML strict equality against the enum value fail even when both values are numerically equal
- When connecting signals, use the overload that takes:
  1. The source object instance
  2. The source object signal
  3. The target object instance (as a context that lets Qt auto-remove this signal if the target is deleted - this is always required)
  4. The target object slot, or a lambda
- In QML JavaScript, prefer `let` and `const` over `var` when declaring variables if possible

**QML Property Bindings:**
- Never use dead-expression tricks (e.g., `root.selectionModel.selection; // binding`) to create binding dependencies — they are unreliable in packaged builds where the QML engine may optimize away the statement
- Instead, use `Connections` with the appropriate signal handler (e.g., `onSelectionChanged`) to reactively update properties
- Never use `parent.parent.someProperty` chains to access delegate properties from child items — they are fragile and break easily. Use IDs instead (e.g., give the delegate an `id: myDelegate` and reference `myDelegate.someProperty`)
- Always qualify the right-hand side of a property assignment with an explicit id (`trackCollectionOperator: root.trackCollectionOperator`), and never write `x: x`. An unqualified name in a binding can resolve to the object being configured (its own property of the same name), a component id, or the component root — and shadowing between these is silent. The dangerous case is passing a property down a chain as `prop: prop`: it looks like a pass-through but self-binds the target to `null`
- Use proper types: annotate signal/function parameters and return types (`signal moved(real x)`, `function fits(width: int): bool`); `var` only for JS-dynamic values (e.g. rows from `ListModel::get()`). Arrow functions cannot have typed parameters — signal handler lambdas are untyped (`onMoved: (x) => …`)
- Provide fallbacks for possibly-null values with optional chaining and nullish coalescing (`root.model?.title() ?? ""`), not `!== null` ternaries
- Cast items returned by generic accessors (`Repeater::itemAt()`, `ListView::currentItem`) to their concrete type before accessing custom members
- Always use the modern QML API when an alternative exists: Qt Quick Layouts (`GridLayout`/`RowLayout`/`ColumnLayout`) instead of the legacy positioners (`Grid`/`Row`/`Column`), pointer handlers instead of `MouseArea` for new interactions, etc. — not the Qt Quick 1-era conveniences
- When a derived QML type replaces a property of its base type, mark the base property `virtual` and declare the derived one `final` (Qt: "Prefer to use final over override"). qmllint reports a replacement without these keywords as `[property-override]`. The keywords declare shadowing: code in the base file keeps reading the base property, so supply a value that the base itself calls or reads through assignment (`hook: root.impl`)

**Style template components:**
- Files under `src/frontends/gui/qml/ZrythmStyle/` are styled stock Qt Quick Controls, not new component types: consumers must see exactly the stock `T.*` template's API. Never add public properties (or other API surface) to them — cross-template coordination through injected properties is a design smell; use the stock control's own API (e.g. `DialogButtonBox.defaultButton`, `Dialog.visible`) instead
- Internal implementation details inside a template (readonly helper properties, functions, child items like `Shortcut` or `Keys` handlers) are fine — the rule covers what consumers could read or set

### UI Design

- We mostly follow [Apple's Human Interface Guidelines](https://developer.apple.com/design/human-interface-guidelines/) for UI/UX decisions
- Use title-style capitalization in menus (e.g., "Show Experimental Translations", not "Show experimental translations")

---

## Key Classes

### UUID-Identifiable Objects

See `UuidIdentifiableObject` in `src/utils/uuid_identifiable_object`.

### QObject-derived Objects

See [QObjectUniquePtr](src/utils/qt.h) for a unique pointer type for QObject-derived objects that takes into account parent ownership and does the right thing automatically. Prefer this over raw pointers when the object owner is the unique parent of the object.

### DSP Graph

See `graph.h`, `graph_node.h` under `src/dsp/`. [`EngineProcessTimeInfo`](src/dsp/graph_node.h) holds timing information that is passed to processing callbacks and is used throughout the code. [`ITransport`](src/dsp/itransport.h) abstracts some common transport functionality needed by the graph.

### Audio Processors & Parameters

See `src/dsp/processor_base.h` for the base processor class and `src/dsp/passthrough_processors.h` for example implementation. See `src/dsp/parameter.h` for processor parameters.

### Tempo Map

The [tempo map](src/dsp/tempo_map.h) is responsible for mapping/converting timeline positions between samples, ticks and seconds.
We are using 960 PPQN.

See also `src/dsp/tempo_map_qml_adapter.h` for a QML wrapper of it.

### Arrangement

[ArrangerObject](src/structure/arrangement/arranger_object.h) is the base class of all arranger object types.

#### Looping Behavior

Some arranger objects are [loopable](src/structure/arrangement/loopable_object.h). Loopable objects always start playback from their "clip start position", then loop indefinitely at their "loop end position" back to the "loop start position" until the object's end position is reached.

### Tracks

[Track](src/structure/tracks/track.h) is the base class of all track types.

---

## Unit Tests

- Use gtest and gmock
- Use QTest for Qt utilities
- Unit tests go under `tests/unit/` with a structure corresponding to the source file path (example: `tests/unit/dsp/tempo_map_test.cpp`)
- Test filenames end in `_test.cpp`
- If a header is needed (to make qmoc happy for example when defining test QObjects), put it in `_test.h`
- Enclose the unit test classes and functions inside the namespace of the class being tested (avoid `using namespace`)
- The CI build jobs compile the test targets with the unity build (`ZRYTHM_UNITY_BUILD`): CMake concatenates the sources of a target, in source-list order, into translation units of 8 files each. The anonymous namespaces of these 8 files act as one scope, so a helper name that two files of one batch define fails the build. Give the helpers of a test file names that are unique in the target, for example by naming the tested concept in them (`kStretchSampleRate`), or wrap the helpers of the file in a namespace named after the file.
- QML (Qt Quick Test) tests live flat in `tests/unit/frontends/gui/qml/` (auto-discovered `tst_*.qml`, one `QmlTests` module) and are named by kind: component tests after the component (`tst_DestructiveButton.qml`), style-template tests after the stock control (`tst_Menu.qml`), and theme/derivation contract tests (pure-function contracts on `ZrythmTheme` and the values in DESIGN.md) go in `tst_ZrythmTheme.qml`
- A visual test checks the pixels that a control draws. Its root is `VisualTestCase`, it hosts the control in `VisualTestWindow`, and it goes in `tst_<Name>Visual.qml` (`tst_StyleTemplatesVisual.qml` for the style templates). The rules and the golden image format are in [doc/dev/visual_testing.md](doc/dev/visual_testing.md)

### Flaky Test Prevention

- Make temp directories unique per test (e.g., prepend test name) and clean them up in teardown — prefer [make_tmp_dir()](src/utils/io_utils.h), which is unique and auto-deleting
- In end-to-end tests, wait on process events (`QProcess::waitForReadyRead()`, `waitForFinished()`) until the condition holds, and give every wait a generous bound that only decides when a failure is reported. The wait for the event is the synchronization; a delay only bounds the failure. The outcome of a test must not depend on a delay in production code.

### Test Utilities

- [ScopedQCoreApplication](tests/helpers/scoped_qcoreapplication.h) (only needed when using QSignalSpy or other facilities that require an active Qt application)
- [ScopedJuceQApplication](tests/helpers/scoped_juce_qapplication.h): Inherits from ScopedQCoreApplication and also runs the JUCE message loop inside Qt's event loop. Only to be used when we can't avoid dependence on JUCE's message loop.
- [MockProcessable, MockTransport](tests/unit/dsp/graph_helpers.h)
- [MockTrack](tests/unit/structure/tracks/mock_track.h)
- [make_tmp_dir()](src/utils/io_utils.h): unique, auto-deleting temp directory (QTemporaryDir-based); use it instead of hand-rolling temp dir creation/cleanup in tests
- Logging can be enabled in tests by calling `init_test_logging()` (`#include "utils/logger.h"`)

---

## Common Practices

- Ensure proper licensing headers (SPDX) on all new files

---

## License and Copyright

- **Main License**: AGPL-3.0 with trademark use limitation
- **File Headers**: All files must include SPDX headers
- **Non-Code Files:** For files that cannot contain SPDX headers (JSON, schemas, images, etc.), add attribution in [`REUSE.toml`](REUSE.toml)

**Copyright Notice Format:**
```cpp
// SPDX-FileCopyrightText: © 2026 Your Name <your@email.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense
```

---

*This document is maintained by the Zrythm development team. Last updated: 2027-01-03*
