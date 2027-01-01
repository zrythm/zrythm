# SPDX-FileCopyrightText: © 2019-2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

cmake_minimum_required(VERSION 3.24)

# We don't use modules (yet)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

if(MSVC)
  # Note: only DLL is allowed, and it must not be redistributed
  # See https://opensource.stackexchange.com/a/7187
  cmake_policy(SET CMP0091 NEW)  # Ensures CMAKE_MSVC_RUNTIME_LIBRARY is respected
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

include(TargetHelpers)

find_package(Git)

set(VERSION_UPDATE_FROM_GIT ${GIT_FOUND})
set(PROJECT_NAME ZRYTHM) # set this temporarily to get the version
include(GetVersionFromGitTag)
string(SUBSTRING "${ZRYTHM_VERSION_STRING_FULL}" 1 -1 ZRYTHM_VERSION_STRING_FULL_WITHOUT_V)

file(WRITE "${CMAKE_BINARY_DIR}/version.env"
  "VERSION_STRING=${ZRYTHM_VERSION_STRING}\n"
  "VERSION_STRING_FULL=${ZRYTHM_VERSION_STRING_FULL}\n"
  "VERSION=${ZRYTHM_VERSION}\n"
  "VERSION_MAJOR=${ZRYTHM_VERSION_MAJOR}\n"
  "VERSION_MINOR=${ZRYTHM_VERSION_MINOR}\n"
  "VERSION_PATCH=${ZRYTHM_VERSION_PATCH}\n"
  "VERSION_AHEAD=${ZRYTHM_VERSION_AHEAD}\n"
  "VERSION_GIT_SHA=${ZRYTHM_VERSION_GIT_SHA}\n"
)

set(ZRYTHM_COMPILER_CACHE "OFF" CACHE STRING "Compiler cache backend: OFF, ccache, or sccache")
set_property(CACHE ZRYTHM_COMPILER_CACHE PROPERTY STRINGS OFF ccache sccache)
if(ZRYTHM_COMPILER_CACHE)
  include(CompilerCache)
endif()

# PCH and a compiler cache combine badly: PCH artifacts are large and slow to
# hash/upload, crushing hit rates. Fail hard so they are never mixed.
if(ZRYTHM_COMPILER_CACHE AND NOT CMAKE_DISABLE_PRECOMPILE_HEADERS)
  message(FATAL_ERROR
    "ZRYTHM_COMPILER_CACHE='${ZRYTHM_COMPILER_CACHE}' is incompatible with precompiled headers. "
    "Pass -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON or -DZRYTHM_COMPILER_CACHE=OFF.")
endif()

#==============================================================================
# Project Configuration
#==============================================================================

project(zrythm
  VERSION ${ZRYTHM_VERSION_MAJOR}.${ZRYTHM_VERSION_MINOR}.${ZRYTHM_VERSION_PATCH}
  HOMEPAGE_URL "https://www.zrythm.org"
  DESCRIPTION "A highly automated and intuitive digital audio workstation (DAW)"
  LANGUAGES C CXX)

if (APPLE)
  enable_language(OBJC)
  enable_language(OBJCXX)
elseif(WIN32)
  enable_language(RC)
endif()

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_POLICY_VERSION_MINIMUM 3.24)
# Enable precompiled headers
set(CMAKE_PCH_INSTANTIATE_TEMPLATES ON)
set(CMAKE_PCH_WARN_INVALID ON)
# set(CMAKE_DISABLE_PRECOMPILE_HEADERS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Prefer static libraries for easier linking
set(BUILD_SHARED_LIBS OFF)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/products/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/products/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/products/lib_static)

set_property(GLOBAL PROPERTY USE_FOLDERS YES)

message(STATUS "Project version: ${PROJECT_VERSION} (${ZRYTHM_VERSION_STRING_FULL})")

#==============================================================================
# Include required modules
#==============================================================================

include(GNUInstallDirs)
include(CMakeDependentOption)
include(CheckSymbolExists)
include(TestBigEndian)
include(CheckLibraryExists)
include(PreventInSourceBuilds)
include(CPM)
set(PKG_CONFIG_USE_CMAKE_PREFIX_PATH TRUE)
find_package(PkgConfig)
find_package(Threads REQUIRED)

#==============================================================================
# Build/Platform-specific configuration
#==============================================================================

if(CMAKE_BUILD_TYPE MATCHES "Release|RelWithDebInfo|MinSizeRel")
  set(ZRYTHM_OPTIMIZED_BUILD ON)
else()
  set(ZRYTHM_OPTIMIZED_BUILD OFF)
endif()

if(UNIX AND NOT APPLE)
  set(OS_GNU ON)
else()
  set(OS_GNU OFF)
endif()

if(NOT APPLE)
  set(OS_NOT_APPLE ON)
else()
  set(OS_NOT_APPLE OFF)
endif()

if(WIN32 AND MINGW)
  set(WIN_MINGW ON)
else()
  set(WIN_MINGW OFF)
endif()

set(OPEN_DIR_CMD)
if(WIN32)
  set(OPEN_DIR_CMD "explorer.exe")
elseif(APPLE)
  set(OPEN_DIR_CMD "open")
else()
  find_program(XDG_OPEN_EXECUTABLE xdg-open REQUIRED)
  set(OPEN_DIR_CMD ${XDG_OPEN_EXECUTABLE})
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  set(ZRYTHM_DEV_BUILD ON)
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
  set(compiler_is_clang TRUE)
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  set(compiler_is_gcc TRUE)
endif()

if(${CMAKE_CXX_COMPILER_ID} MATCHES "GNU|Clang")
  set(compiler_gnulike TRUE)
else()
  set(compiler_gnulike FALSE)
endif()

# Minimum compiler version requirements
# GCC 14+ or Clang 19+ are required for adequate C++23 support
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  if(CMAKE_CXX_COMPILER_VERSION VERSION_LESS "14.0")
    message(FATAL_ERROR
      "GCC 14 or later is required to build Zrythm.\n"
      "Your GCC version: ${CMAKE_CXX_COMPILER_VERSION}\n"
      "Please update GCC to version 14 or later.")
  endif()
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
  if(CMAKE_CXX_COMPILER_VERSION VERSION_LESS "19.0")
    message(FATAL_ERROR
      "Clang 19 or later is required to build Zrythm.\n"
      "Your Clang version: ${CMAKE_CXX_COMPILER_VERSION}\n"
      "Please update Clang to version 19 or later.")
  endif()
endif()

#==============================================================================
# Options
#==============================================================================

# Options
option(ZRYTHM_TESTS "Enable/build tests" OFF)
if(ZRYTHM_TESTS)
  include(CTest)
  enable_testing()
endif()
cmake_dependent_option(ZRYTHM_BENCHMARKS "Build benchmarks" OFF "ZRYTHM_TESTS" OFF)
cmake_dependent_option(ZRYTHM_QML_TESTS "Build QML tests" OFF "ZRYTHM_TESTS" OFF)
cmake_dependent_option(ZRYTHM_E2E_TESTS "Build end-to-end tests" OFF "ZRYTHM_TESTS" OFF)
cmake_dependent_option(ZRYTHM_CAPTURE_TOOL "Build the capture tool that captures and checks the figures of the manual" OFF "ZRYTHM_TESTS" OFF)
option(ZRYTHM_MAINTAINER_MODE "Whether to enable maintainer options (only for use by Zrythm maintainers/developers)" OFF)
cmake_dependent_option(ZRYTHM_IS_INSTALLER_VER "Build installer version" OFF "ZRYTHM_MAINTAINER_MODE" OFF)
cmake_dependent_option(ZRYTHM_IS_TRIAL_VER "Build trial version" OFF "ZRYTHM_MAINTAINER_MODE" OFF)
set(ZRYTHM_PACKAGE_VERSION "${ZRYTHM_VERSION_STRING_FULL_WITHOUT_V}" CACHE STRING "Version to use/force (when making an installer package)")
option(ZRYTHM_PROFILING "Build with profiling (for gprof)" OFF)
option(ZRYTHM_MANPAGE "Build and install manpage" ${OS_GNU})
option(ZRYTHM_SHELL_COMPLETIONS "Build and install shell completions" ${UNIX})
option(ZRYTHM_USER_MANUAL "Build and install user manual" OFF)
cmake_dependent_option(ZRYTHM_MANUAL_FIGURES "Capture the figures of the manual with the capture tool when the manual is built" ON "ZRYTHM_USER_MANUAL;ZRYTHM_CAPTURE_TOOL;OS_GNU" OFF)
cmake_dependent_option(ZRYTHM_STRICT_SPHINX_OPTS "Use strict sphinx options (for docs, fail on warnings)" OFF "ZRYTHM_USER_MANUAL" OFF)
option(ZRYTHM_STRICT "Compile and link with strict flags (warnings as errors, etc.)" OFF)
# Enable extra optimizations only if building with O1 or above
option(ZRYTHM_EXTRA_OPTIMIZATIONS "Compile and link with extra optimizations (for performance)" ${ZRYTHM_OPTIMIZED_BUILD})
cmake_dependent_option(ZRYTHM_EXTRA_EXTRA_OPTIMIZATIONS "Compile and link with more aggressive optimizations (experimental)" OFF "ZRYTHM_EXTRA_OPTIMIZATIONS" OFF)
cmake_dependent_option(ZRYTHM_NATIVE_OPTIMIZATIONS "Compile and link with native (-march/-mtune=native) optimizations (for performance)" OFF "ZRYTHM_EXTRA_OPTIMIZATIONS" OFF)
option(ZRYTHM_EXTRA_DEBUG_INFO "Compile and link with extra debug info (for debugging) (-g3)" OFF)
option(ZRYTHM_TIME_TRACE "Generate Clang time trace files (-ftime-trace) for performance profiling" OFF)
set(ZRYTHM_ASIO_SDK_PATH "C:\\ASIOSDK\\2.3.4" CACHE STRING "Root path of ASIO SDK (there should be a 'common` directory here)" )
option(ZRYTHM_CHECK_UPDATES "Check for updates on startup" ON)
option(ZRYTHM_DEBUG_QML "Enable QML debugging service (opens a debug port)" OFF)
option(ZRYTHM_IS_FLATPAK "Whether building for a Flatpak" OFF)
cmake_dependent_option(ZRYTHM_FOR_FLATHUB "Build for FlatHub (for packaging)" OFF "ZRYTHM_IS_FLATPAK" OFF)
option(ZRYTHM_RECORD_SWITCHES "Record compiler switches for debugging (if supported)" OFF)
option(ZRYTHM_ENABLE_SANITIZER_ADDRESS "Compile with address sanitizer" OFF)
option(ZRYTHM_ENABLE_SANITIZER_UNDEFINED_BEHAVIOR "Compile with undefined behavior sanitizer" OFF)
option(ZRYTHM_ENABLE_SANITIZER_THREAD "Compile with thread sanitizer" OFF)
option(ZRYTHM_ENABLE_SANITIZER_MEMORY "Compile with memory sanitizer" OFF)
option(ZRYTHM_ENABLE_SANITIZER_REALTIME "Compile with realtime sanitizer" OFF)
option(ZRYTHM_TRACY "Enable Tracy profiling instrumentation" OFF)
option(ZRYTHM_UNITY_BUILD "Enable unity builds where possible" OFF)
option(ZRYTHM_VERIFY_INTERFACE_HEADER_SETS OFF)
option(ZRYTHM_COVERAGE "Build with --coverage" OFF)
set(ZRYTHM_MSVC_RELEASE_ARCH "" CACHE STRING "/arch: flag to use when making release builds on MSVC")

# Dependency feature options
option(ZRYTHM_WITH_ASIO "Build with ASIO support (Windows only)" OFF) # ${WIN32})
option(ZRYTHM_WITH_JACK "Build with JACK support" OFF) # ${OS_GNU})
option(ZRYTHM_WITH_LIBDW "Build with libdw support (better backtraces)" OFF) # ${OS_GNU})
option(ZRYTHM_WITH_VALGRIND "Compile with valgrind lib (only for debugging)" OFF)

#==============================================================================
# Required Programs
#==============================================================================

find_package(Gettext)
include(FindPython3)
if (${ZRYTHM_SHELL_COMPLETIONS})
  find_program(FLEX_EXECUTABLE "flex" REQUIRED)
endif()
find_program(FAUST_EXECUTABLE "faust")
find_program(ITSTOOL_EXECUTABLE itstool)
if(APPLE)
  find_program(RSVG_CONVERT_EXECUTABLE rsvg-convert
    PATHS /opt/homebrew/Cellar/librsvg/2.60.0/bin
    REQUIRED
  )
elseif(WIN32)
  find_program(MAGICK_EXECUTABLE "magick"
    PATHS "C:/Program Files/ImageMagick-7.1.1-Q16-HDRI"
  )
endif()

#==============================================================================
# Common Variables
#==============================================================================

set(prog_name "Zrythm")
set(prog_name_lowercase "zrythm")
set(bundle_identifier "org.zrythm.Zrythm")
set(copyright_name "Alexandros Theodotou")
set(copyright_years "2018-2026")
set(main_repo_url "https://gitlab.zrythm.org/zrythm/zrythm")
set(issue_tracker_url "${main_repo_url}/-/work_items")
set(chatroom_url "https://matrix.to/#/#zrythmdaw:matrix.org")
set(user_manual_url "https://manual.zrythm.org/en/next/index.html")
set(faq_url "https://manual.zrythm.org/en/next/getting-started/faq.html")
# VCS tag
set(PACKAGE_VERSION "${ZRYTHM_VERSION}") # FIXME check
# this always uses the latest release version from VERSION.txt
set(RELEASE_VERSION "${ZRYTHM_VERSION}") # FIXME check
set(zrythm_datadir "${CMAKE_INSTALL_FULL_DATADIR}/${prog_name_lowercase}")
set(themesdir "${zrythm_datadir}/themes")
set(themes_css_dir "${themesdir}/css")
set(samplesdir "${zrythm_datadir}/samples")
set(sourceviewstylesdir "${zrythm_datadir}/sourceview-styles")
set(docdir "${CMAKE_INSTALL_FULL_DATADIR}/doc/${prog_name_lowercase}")
set(zrythm_libdir "${CMAKE_INSTALL_FULL_LIBDIR}/${prog_name_lowercase}")
set(fontsdir "${CMAKE_INSTALL_FULL_DATADIR}/fonts/${prog_name_lowercase}")
set(CHECK_UPDATES ${ZRYTHM_CHECK_UPDATES})
set(FLATPAK_BUILD ${ZRYTHM_IS_FLATPAK})
set(FOR_FLATHUB ${ZRYTHM_FOR_FLATHUB})
if(ZRYTHM_IS_TRIAL_VER)
  set(TRIAL_MAX_TRACKS 25)
endif()
set(new_issue_url "${issue_tracker_url}/new")
set(privacy_policy_url "https://www.zrythm.org/en/privacy.html")
set(donation_url "https://www.zrythm.org/en/community.html#donate")
set(purchase_url "https://www.zrythm.org/en/download.html")
set(license_url "${main_repo_url}/-/raw/master/LICENSES/LicenseRef-ZrythmLicense.txt")
set(trademark_policy_url "${main_repo_url}/-/raw/master/TRADEMARKS.md")
set(bug_report_api_endpoint "https://accounts.zrythm.org/api/v1/error-reports/new")
set(latest_release_ver_url "https://www.zrythm.org/zrythm-version.txt")
set(PLUGIN_SCANNER_UUID "f47ac10b")
set(ZRYTHM_SVG_ICON "${CMAKE_CURRENT_SOURCE_DIR}/src/frontends/gui/resources/icons/zrythm-dark/scalable/apps/zrythm.svg")
set(ZRYTHM_ICNS_FILE_NAME "Zrythm.icns")
set(ZRYTHM_ICNS_FILE_PATH "${CMAKE_CURRENT_BINARY_DIR}/${ZRYTHM_ICNS_FILE_NAME}")
set(ZRYTHM_ICO_FILE "${CMAKE_CURRENT_SOURCE_DIR}/data/platform/windows/zrythm.ico")
set(ZRYTHM_BMP_FILE "${CMAKE_CURRENT_BINARY_DIR}/Zrythm.bmp")

# if latest version in changelog is the project's
# version, add the changelog to the config
file(READ "${CMAKE_SOURCE_DIR}/CHANGELOG.md" chlog_full)
string(REPLACE "\n## [" ";[" chlog_list "${chlog_full}")
list(LENGTH chlog_list chlog_list_len)
list(GET chlog_list 1 chlog)
string(STRIP "${chlog}" chlog)
if(chlog MATCHES "^\\[${ZRYTHM_VERSION}\\] -")
  string(REGEX MATCH " - ([^\n]+)" _ "${chlog}")
  set(chlog_date "${CMAKE_MATCH_1}")
  string(REPLACE "${chlog_date}\n" ";" chlog_list "${chlog}")
  list(GET chlog_list 1 chlog)

  set(HAVE_CHANGELOG 1)
  set(CHANGELOG_DATE "${chlog_date}")
  string(REPLACE "\"" "\\\"" chlog "${chlog}")
  string(REPLACE "\n" "\\n" CHANGELOG_TXT "${chlog}")
  # quick hack - eventually reuse the XML from appdata.xml
  string(REPLACE "\n" "</p><p>" CHANGELOG_TXT_FOR_ABOUT_DIALOG "${chlog}")
endif()

# Used for building manpages, manual, etc., using foreach.
set(language_mappings
  "af_ZA/Afrikaans"
  "ar/عربي"
  "ca/Català"
  "de/Deutsch"
  "el/Ελληνικά"
  "en/English"
  "en_GB/English UK"
  "es/Español"
  "fa/فارسی"
  "fr/Français"
  "gl/Galego"
  "he/עִבְרִית"
  "hi/हिन्दी"
  "hu/magyar nyelv"
  "id/bahasa Indonesia"
  "it/Italiano"
  "ja/日本語"
  "ko/한국어"
  "nb_NO/Bokmål"
  "mk/македонски"
  "nl/Nederlands"
  "pl/Polski"
  "pt/Português"
  "pt_BR/Português BR"
  "ru/Русский"
  "sv/Svenska"
  "th/ภาษาไทย"
  "tr/Türkiye"
  "uk/Українська"
  "vi/Tiếng Việt"
  "zh_Hans/简体中文"
  "zh_Hant/繁體中文"
)

foreach(lang_pair ${language_mappings})
  string(REPLACE "/" ";" lang_list ${lang_pair})
  list(GET lang_list 0 lang_code)
  list(GET lang_list 1 lang_name)
  # message(STATUS "Language ${lang_code}: ${lang_name}")
endforeach()

set(locales_list)
set(locales_list_no_en)
foreach(lang_pair ${language_mappings})
  string(REPLACE "/" ";" lang_list ${lang_pair})
  list(GET lang_list 0 lang_code)
  list(APPEND locales_list ${lang_code})
  if(NOT ${lang_code} STREQUAL "en")
    list(APPEND locales_list_no_en ${lang_code})
  endif()
endforeach()

string(JOIN " " locales_str ${locales_list})
message(STATUS "Locales: ${locales_str}")

# JUCE properties
set_directory_properties(PROPERTIES
  JUCE_COMPANY_NAME "Zrythm"
  JUCE_COMPANY_WEBSITE "${PROJECT_HOMEPAGE_URL}"
  JUCE_COMPANY_COPYRIGHT  "Copyright (c) ${copyright_years} - ${copyright_name}"
)

#==============================================================================
# Required Packages
#==============================================================================

check_symbol_exists(mlock "sys/mman.h" HAVE_MLOCK)

find_package(Python3 COMPONENTS Interpreter REQUIRED)

add_library(_zrythm_include_dirs INTERFACE)
target_include_directories(_zrythm_include_dirs
  INTERFACE
  "${CMAKE_SOURCE_DIR}/src"
  "${CMAKE_BINARY_DIR}/src"
)
add_library(zrythm::include_dirs ALIAS _zrythm_include_dirs)

#==============================================================================
# Global Flags
#==============================================================================

# for some reason this is needed on mingw
if (${WIN_MINGW})
  # if not building an msys2 package, this might
  # also need -Wl,-allow-multiple-definition
  # see https://stackoverflow.com/questions/11267877/mingw-multiple-definition-of-unwind-resume
  add_link_options(-lssp)
endif()

if(WIN32)
  add_compile_definitions(
    _USE_MATH_DEFINES=1
    _UNICODE
    UNICODE
    NOMINMAX
  )
endif()

# GCC 16+ rejects __attribute__((pure)) before noexcept in lambdas;
# debug_assert hardcodes noexcept after DEBUG_ASSERT_PURE_FUNCTION
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 16)
  add_compile_definitions(DEBUG_ASSERT_PURE_FUNCTION=)
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "AppleClang")
  # enable in case we need parallel execution
  # add_compile_definitions(-fexperimental-library)
endif()

if(OS_GNU AND compiler_gnulike)
  # drop unused library dependencies
  set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,--as-needed")
endif()

add_library(_zrythm_compile_options INTERFACE)
add_library(_zrythm_warning_flags INTERFACE)
add_library(_zrythm_coverage_lib INTERFACE)

if(ZRYTHM_OPTIMIZED_BUILD)
  # LTO (skipped on ARM64EC: the MSVC backend crashes with C1001 during
  # /LTCG links)
  if(NOT (MSVC AND CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "ARM64EC"))
    include(CheckIPOSupported)
    check_ipo_supported(RESULT ipo_supported)
    if(ipo_supported)
      set(CMAKE_INTERPROCEDURAL_OPTIMIZATION TRUE)
    endif()
  endif()

  if(compiler_is_gcc)
    target_compile_options(_zrythm_compile_options INTERFACE -ffunction-sections -fdata-sections)
    target_link_options(_zrythm_compile_options INTERFACE -Wl,--gc-sections)
  elseif(MSVC)
    target_link_options(_zrythm_compile_options INTERFACE /OPT:ICF)
  endif()
endif()

if(compiler_gnulike)
  target_compile_options(_zrythm_warning_flags INTERFACE -Wall -Wextra) # -Weffc++)
  if(compiler_is_clang)
    # target_compile_options(_zrythm_compile_options INTERFACE -Weverything)
  endif()
  if(ZRYTHM_COVERAGE)
    target_compile_options(_zrythm_coverage_lib INTERFACE --coverage)
    target_link_options(_zrythm_coverage_lib INTERFACE --coverage)
  endif()
elseif(MSVC)
  target_compile_options(_zrythm_warning_flags INTERFACE /W3)
endif()

# disable some warnings added by -Wextra
if(compiler_gnulike)
  target_compile_options(_zrythm_warning_flags
    INTERFACE
      -Wformat=2
      -Wno-unused-parameter
      -Wno-attributes
  )
  if(compiler_is_gcc)
    target_compile_options(_zrythm_warning_flags
      INTERFACE
        -Wno-non-template-friend
        # -Winterference-size warns that the value of
        # std::hardware_destructive_interference_size can differ between
        # compiler versions or tuning flags. All zrythm libraries are static
        # and are compiled in one build with one flag set, so all translation
        # units agree on the value, and the target-specific value is wanted
        # (e.g. 128-byte cache lines on some ARM targets).
        -Wno-interference-size
    )
  endif()
endif()

if(ZRYTHM_RECORD_SWITCHES AND compiler_is_gcc AND NOT WIN32)
  target_compile_options(_zrythm_compile_options INTERFACE -frecord-gcc-switches)
endif()

if(ZRYTHM_NATIVE_OPTIMIZATIONS)
  if(compiler_gnulike)
    target_compile_options(_zrythm_compile_options INTERFACE -march=native -mtune=native)
  endif()
endif()

if(ZRYTHM_TIME_TRACE)
  if(compiler_is_clang)
    target_compile_options(_zrythm_compile_options INTERFACE -ftime-trace)
  else()
    message(WARNING "-ftime-trace is only supported by Clang")
  endif()
endif()

if(ZRYTHM_PROFILING)
  if(compiler_gnulike)
    target_compile_options(_zrythm_compile_options INTERFACE -pg no-pie)
  endif()
  if(${ZRYTHM_EXTRA_OPTIMIZATIONS})
    message(FATAL_ERROR "Profiling and extra optimizations are incompatible")
  endif()
endif()

if(ZRYTHM_EXTRA_OPTIMIZATIONS)
  if(compiler_gnulike)
    target_compile_options(_zrythm_compile_options INTERFACE
      -ffast-math -freciprocal-math -funroll-loops)

    # -O1 turns this on, but it may break backtraces so explicitly turn it
    # off on builds supposed to be debuggable
    # target_compile_options(_zrythm_compile_options INTERFACE -fno-omit-frame-pointer)
  elseif(MSVC)
    if(ZRYTHM_MSVC_RELEASE_ARCH)
      add_compile_options(/arch:${ZRYTHM_MSVC_RELEASE_ARCH})
    endif()
    add_compile_options(/fp:fast)
  endif()
  if(compiler_is_gcc)
    target_compile_options(_zrythm_compile_options INTERFACE -fprefetch-loop-arrays)
  endif()
endif()

if(ZRYTHM_EXTRA_EXTRA_OPTIMIZATIONS)
  if(compiler_gnulike)
    # TODO check
    # -Ofast -fgraphite-identity -floop-nest-optimize -fdevirtualize-at-ltrans -fipa-pta -fno-semantic-interposition -flto=4 -fuse-linker-plugin -floop-nest-optimize -floop-parallelize-all -ftree-parallelize-loops=4

    target_compile_options(_zrythm_compile_options INTERFACE
      # not allowed on clang + C
      -fno-signed-zeros
      -fno-trapping-math
      -ffp-contract=fast
      -fmodulo-sched
    )
  endif()
endif()

if(ZRYTHM_EXTRA_DEBUG_INFO)
  if(compiler_gnulike)
    target_compile_options(_zrythm_compile_options INTERFACE
      -g3
      -rdynamic
      -funwind-tables
      -fasynchronous-unwind-tables
      # not supported on clang - not sure what it does either
      #'-fno-toplevel-reorder',
    )
  endif()
endif()

if(WIN32)
  if(MSVC)
    add_compile_options(/utf-8)

    target_compile_options(_zrythm_compile_options INTERFACE
      "/Zc:__cplusplus"
      # Some files are too big causing compilation errors - this increases the section limit in object files.
      # It requires slightly higher RAM but compilation time difference is negligible, so enable globally.
      /bigobj
      # Since incorporating mp-units, I've started getting error C2131: expression did not evaluate to a constant
      # failure was caused by evaluation exceeding step limit of 1048576 (/constexpr:steps<NUMBER>)
      # Increasing the step limit as below fixed the issue
      /constexpr:steps10000000
    )
  else() # mingw
    add_compile_options(-fno-ms-extensions)
    target_compile_options(_zrythm_compile_options INTERFACE
      -mms-bitfields
      -mwindows
      #-mstackrealign
      -Wl,-Bdynamic
      -Wl,-as-needed)
  endif()
elseif(APPLE)
  target_compile_options(_zrythm_compile_options INTERFACE
    # For std::jthread (not needed anymore since Xcode 26)
    # -fexperimental-library
  )
endif()

add_library(_zrythm_strict_warning_flags INTERFACE)
if(ZRYTHM_STRICT)
  if(compiler_gnulike)
    if(NOT APPLE) # apple clang doesn't understand these
      target_compile_options(_zrythm_strict_warning_flags INTERFACE
        -Werror=format-overflow
        -Werror=format-truncation
        -Werror=return-local-addr
      )
    endif()

    target_compile_options(_zrythm_strict_warning_flags INTERFACE
      -Werror=alloca
      -Werror=cast-align
      -Werror=cast-qual
      # -Werror=ctor-dtor-privacy  # disabled: JUCE headers trigger this
      -Wdeprecated
      -Werror=format-signedness
      -Wframe-larger-than=65536 # 64 KiB
      -Werror=multichar
      -Werror=non-virtual-dtor
      -Werror=range-loop-construct

      # TODO: re-enable and fix errors
      # -Werror=conversion

      -Werror=disabled-optimization
      -Werror=pointer-arith
      -Werror=enum-conversion
      -Werror=overlength-strings

      # errors on qml/intermediate files
      # -Werror=missing-declarations
      # -Werror=float-equal
      # -Werror=missing-braces

      -Werror=int-to-pointer-cast

      # maybe not needed but keep for future reference
      #-Werror=double-promotion

      -Werror=shadow
      -Werror=address
      -Werror=undef
      -Werror=unused
      -Werror=vla
      -fstrict-aliasing
      -Wstrict-aliasing=2
      -Werror=strict-aliasing
      -Werror=strict-overflow
      -Wstrict-overflow=2
      -fstrict-overflow
      -Werror=init-self
      -Werror=write-strings
      -Werror=sign-compare
      -Werror=float-conversion
      -Werror=uninitialized
      -Werror=return-type
      -Werror=switch
      -Werror=overflow
      -Werror=array-bounds
      -Werror=enum-compare
      -Werror=misleading-indentation
      -Werror=int-in-bool-context
      -Werror=type-limits
      -Werror=endif-labels
      -Werror=logical-not-parentheses
      -Werror=parentheses
      # GCC reports this through -Wparentheses, clang needs it named
      -Werror=dangling-else
      -Werror=comment
      -Werror=sizeof-pointer-div
      -Werror=shift-count-overflow
      -Werror=free-nonheap-object
      -Werror=nonnull
      -Werror=tautological-compare
      -Werror=unused-result
      -Werror=range-loop-construct

      # this gets triggered on asserts on gcc...
      # -Werror=unused-variable

      #-Wanalyzer-too-complex
      #-Werror=analyzer-too-complex
      -Werror=inline
      -Werror=sizeof-array-argument
      -Werror=odr
      -Werror=narrowing

      # these interfere with gbenchmark
      # -Werror=overloaded-virtual
      # -Werror=redundant-decls

      # disabled because it wants all class members initialized in the
      # constructor initializer list
      # -Werror=effc++

      -Werror=reorder
      -Werror=sequence-point
      -Werror=invalid-constexpr
      -Werror=pessimizing-move
      -Werror=redundant-move
      -pedantic-errors
      -Werror=pedantic
    )
    endif()
  if(compiler_is_gcc)
    target_compile_options(_zrythm_strict_warning_flags INTERFACE
      -ftemplate-backtrace-limit=0
      #-Wsuggest-attribute=pure
      #-Wsuggest-attribute=const
      #-Wsuggest-attribute=noreturn
      -Wsuggest-attribute=format
      -Wsuggest-attribute=malloc
      -Wsuggest-attribute=cold
      # only do the following on GCC because clang reports unnecessary errors
      # TODO fix and re-enable
      #-Werror=sign-conversion
      -Werror=implicit-fallthrough
      -Werror=format=2
      -Werror=endif-labels
      -Werror=clobbered
      -Werror=logical-op
      -Werror=stringop-truncation
      -Werror=duplicated-branches
      -Werror=duplicated-cond
      -Werror=maybe-uninitialized
      -Werror=multistatement-macros
      -Werror=use-after-free
      -Werror=nonnull-compare
      -Werror=bool-compare
      -Werror=lto-type-mismatch
      -Werror=dangling-reference
      -Werror=dangling-pointer
      -Werror=missing-template-keyword
      # -Werror=noexcept # TODO: investigate further
      -Wformat-overflow=2

      # -fanalyzer
      -Werror=analyzer-possible-null-dereference
      # false positives with GCC
      #-Werror=analyzer-malloc-leak
      # -Werror=analyzer-null-dereference
      -Werror=analyzer-null-argument
      -Werror=analyzer-use-after-free
      -Werror=analyzer-possible-null-argument
      -Werror=analyzer-double-free
      # false positives with GCC
      #-Werror=analyzer-file-leak
      # GCC still makes mistakes
      #-Werror=analyzer-use-of-uninitialized-value
      -Werror=analyzer-out-of-bounds
      -Werror=analyzer-deref-before-check
      -Werror=analyzer-allocation-size
      -Werror=analyzer-exposure-through-uninit-copy
      #-Werror=analyzer-imprecise-fp-arithmetic
      -Werror=analyzer-infinite-recursion
      -Werror=analyzer-jump-through-null
      -Werror=analyzer-fd-leak
    )
  elseif(compiler_is_clang)
    target_compile_options(_zrythm_strict_warning_flags INTERFACE
      -Werror=vla-cxx-extension
      -Werror=sentinel
      -Werror=return-stack-address
      -Werror=abstract-final-class
      -Werror=null-dereference
      -Werror=defaulted-function-deleted

      # GCC's -Wshadow already reports a lambda parameter that hides a local
      # of the enclosing function, clang's does not. The flag also reports
      # an init-capture named after the variable it initializes from, which
      # GCC does not report either.
      -Werror=shadow-uncaptured-local
      # -Wexit-time-destructors
      # -Wglobal-constructors
      -fsafe-buffer-usage-suggestions

      # Note: broken in gcc 14.2.1 and 15.1.1 so moved to clang only
      # https://gcc.gnu.org/bugzilla/show_bug.cgi?id=99642
      -Werror=mismatched-tags

      # For RealtimeSanitizer compile-time checks
      # TODO: enable and convert to -Werror=
      # -Wfunction-effects
      -Wperf-constraint-implies-noexcept
    )
    # Dangling pointer/reference/view analysis, added in clang 23
    if(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 23)
      target_compile_options(_zrythm_strict_warning_flags INTERFACE
        -Werror=lifetime-safety-permissive
      )
    endif()
  elseif(MSVC)
  endif()
endif()
add_library(zrythm::coverage ALIAS _zrythm_coverage_lib)
add_library(zrythm::compile_options ALIAS _zrythm_compile_options)
add_library(zrythm::warning_flags ALIAS _zrythm_warning_flags)
add_library(zrythm::strict_warning_flags ALIAS _zrythm_strict_warning_flags)
add_library(_zrythm_all_compile_options INTERFACE)
target_link_libraries(_zrythm_all_compile_options INTERFACE
  zrythm::compile_options
  zrythm::warning_flags
  zrythm::strict_warning_flags
  zrythm::coverage
)
add_library(zrythm::all_compile_options ALIAS _zrythm_all_compile_options)

# Sanitizers
add_library(_sanitizers_lib INTERFACE)
include(Sanitizers)
enable_sanitizers(_sanitizers_lib
  ZRYTHM_ENABLE_SANITIZER_ADDRESS
  ZRYTHM_ENABLE_SANITIZER_LEAK
  ZRYTHM_ENABLE_SANITIZER_UNDEFINED_BEHAVIOR
  ZRYTHM_ENABLE_SANITIZER_THREAD
  ZRYTHM_ENABLE_SANITIZER_MEMORY
  ZRYTHM_ENABLE_SANITIZER_REALTIME
)
add_library(zrythm::sanitizers ALIAS _sanitizers_lib)

# Apply sanitizers to all Zrythm targets (static libs + exe + tests), not just the exe
target_link_libraries(_zrythm_all_compile_options INTERFACE zrythm::sanitizers)

##############################################################
# More dependencies
##############################################################

CPMUsePackageLock(package-lock.cmake)

find_package(nlohmann_json REQUIRED)
# Project enums serialize as names through utils/serialization.h. Disable
# nlohmann's default integer enum serialization so a translation unit that
# lacks that header fails to compile instead of emitting conflicting
# definitions.
target_compile_definitions(nlohmann_json::nlohmann_json
  INTERFACE JSON_DISABLE_ENUM_SERIALIZATION=1)
find_package(nlohmann_json_schema_validator REQUIRED)

CPMGetPackage(clap)
CPMGetPackage(clap-helpers)

# VST3 SDK - creates the base/pluginterfaces/sdk_common/sdk/sdk_hosting targets
CPMGetPackage(vst3sdk)
include(SetupVst3Sdk)

# zlib: JUCE uses it for its zip and gzip code, the QML tests for golden images
find_package(ZLIB REQUIRED)

add_subdirectory(ext)

find_package(SndFile REQUIRED)
set(HAVE_OPUS TRUE)

# lilv (+ its lv2/serd/sord/sratom/zix chain, from Conan) for native LV2
# plugin discovery/hosting
find_package(lilv REQUIRED)
# CMakeDeps exposes resdirs only per-config (e.g. lv2_RES_DIRS_DEBUG) -
# map to the config in use so the LV2 spec bundles can be located
string(TOUPPER "${CMAKE_BUILD_TYPE}" _lv2_build_type_upper)
if(NOT DEFINED lv2_RES_DIRS AND DEFINED lv2_RES_DIRS_${_lv2_build_type_upper})
  set(lv2_RES_DIRS "${lv2_RES_DIRS_${_lv2_build_type_upper}}")
endif()
unset(_lv2_build_type_upper)
if(NOT DEFINED lv2_RES_DIRS)
  message(FATAL_ERROR
    "lv2_RES_DIRS not found: a single-config generator with CMAKE_BUILD_TYPE set is required for CMakeDeps' per-config variables")
endif()

pkg_check_modules(CHROMAPRINT libchromaprint IMPORTED_TARGET)
add_library(_zrythm_chromaprint_lib INTERFACE)
if(CHROMAPRINT_FOUND AND FALSE) # disable for now
  set(HAVE_CHROMAPRINT TRUE)
  target_link_libraries(_zrythm_chromaprint_lib INTERFACE PkgConfig::CHROMAPRINT)
endif()
add_library(zrythm::chromaprint_lib ALIAS _zrythm_chromaprint_lib)

find_package(zstd REQUIRED)
find_package(wavpack REQUIRED)

find_package(xxHash REQUIRED)

find_package(MPMCQueue REQUIRED)

# not used, might use in the future
if(0)
  pkg_check_modules(VAMP_SDK vamp-sdk IMPORTED_TARGET)
  pkg_check_modules(VAMP_HOST_SDK vamp-hostsdk IMPORTED_TARGET)
  if((WIN32 AND NOT MSVC) OR (NOT VAMP_FOUND) OR (NOT VAMP_HOST_SDK_FOUND))
    FetchContent_Declare(
      vamp-sdk
      GIT_REPOSITORY https://github.com/vamp-plugins/vamp-plugin-sdk.git
      # master on 2024-10-01
      GIT_TAG 703438d8e55dbfd1c2021d0bc12e36edd1e227e2
      GIT_SHALLOW TRUE
      EXCLUDE_FROM_ALL
      SYSTEM
    )
    FetchContent_MakeAvailable(vamp-sdk)
  else()
    add_library(vamp-plugin-sdk::vamp-hostsdk ALIAS PkgConfig::VAMP_HOST_SDK)
    add_library(vamp-plugin-sdk::vamp-sdk ALIAS PkgConfig::VAMP_SDK)
  endif()
endif()

find_package(magic_enum REQUIRED)
find_package(fmt REQUIRED)
# CPMGetPackage(fast_float) # dependency of scn
find_package(scn REQUIRED)

# spdlog
find_package(spdlog REQUIRED)
add_library(_spdlog_lib INTERFACE)
target_link_libraries(_spdlog_lib INTERFACE spdlog::spdlog)
target_compile_definitions(_spdlog_lib INTERFACE
  SPDLOG_FMT_EXTERNAL
  SPDLOG_ACTIVE_LEVEL=SPDLOG_LEVEL_TRACE
)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_definitions(_spdlog_lib INTERFACE
    SPDLOG_FUNCTION=__PRETTY_FUNCTION__
  )
else()
  target_compile_definitions(_spdlog_lib INTERFACE
    SPDLOG_FUNCTION=__FUNCTION__
  )
endif()
add_library(zrythm::spdlog ALIAS _spdlog_lib)

# pkg_check_modules(RUBBERBAND rubberband REQUIRED IMPORTED_TARGET)

find_package(Boost REQUIRED)

if(MSVC AND CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "ARM64EC")
  # ARM64EC defines _M_X64, which makes Boost.Unordered enable its SSE2
  # group-matching path; MSVC's SSE2-to-ARM64EC intrinsic translation
  # miscompiles it under /O2 (hash lookups fail), so use the scalar path
  target_compile_definitions(Boost::headers INTERFACE BOOST_UNORDERED_DISABLE_SSE2)
endif()

find_package(gsl-lite REQUIRED)
find_package(type_safe REQUIRED)
# mp-units fails to compile on AppleClang and also Au seems more ergonomic
find_package(Au REQUIRED)

if(ZRYTHM_TESTS)
  # For Windows: Prevent overriding the parent project's compiler/linker settings
  set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
  find_package(GTest REQUIRED)
endif()

if(ZRYTHM_BENCHMARKS)
  find_package(benchmark REQUIRED)
endif()

find_package(TBB REQUIRED)
CPMGetPackage(farbot)
find_package(pffft REQUIRED)
# loop-tempo-estimator links a target named pffft
add_library(pffft ALIAS PFFFT::PFFFT)
CPMGetPackage(loop-tempo-estimator)

if(ZRYTHM_TRACY)
  find_package(Tracy REQUIRED)
endif()

# Qt ships the CanvasPainter C++ module without QML type info, which leaves
# qmllint/qmlls unable to resolve the QML types that derive from
# QCanvasPainterItem. Provide a supplemental module description under the
# build dir and register that dir as an additional Qt package prefix so the
# QML tooling picks it up as an import path.
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/qml/CanvasPainter")
file(COPY
    "${CMAKE_CURRENT_SOURCE_DIR}/src/frontends/gui/qml/typeinfo/CanvasPainter/qmldir"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/frontends/gui/qml/typeinfo/CanvasPainter/plugins.qmltypes"
  DESTINATION "${CMAKE_BINARY_DIR}/qml/CanvasPainter"
)
list(APPEND _qt_additional_packages_prefix_paths "${CMAKE_BINARY_DIR}")
set(QT_ADDITIONAL_PACKAGES_PREFIX_PATH "${CMAKE_BINARY_DIR}")
# Generate .qmlls.ini files next to the QML modules so the QML language
# server can resolve the project's types from the build directory
set(QT_QML_GENERATE_QMLLS_INI ON)

find_package(Qt6 6.12
  COMPONENTS
    Core
    Gui
    Widgets
    Quick
    # script engine of the scripting frontend
    Qml
    # QModelIndex in the QML type info of the item model libraries
    QmlModels
    # MCP frontend
    Network
    QuickControls2
    Concurrent
    LinguistTools
    QuickTest
    Test
    TaskTree
    CanvasPainter
    Svg
    # for QRhi (offscreen QML rendering for X11 plugin window headers);
    # limited-compatibility API - fine since we pin the Qt version
    GuiPrivate
    # HTTP server of the MCP frontend
    HttpServer
  REQUIRED
)
qt_standard_project_setup(
  I18N_TRANSLATED_LANGUAGES ${locales_list_no_en}
)
qt_policy(SET QTP0001 NEW)
qt_policy(SET QTP0004 NEW)
qt_policy(SET QTP0005 NEW)
target_compile_definitions(Qt6::Core INTERFACE
  # QT_VERSION_CHECK(6, 12, 0); enables QT_LEAN_HEADERS, so each header
  # must include the Qt types it uses directly
  "QT_ENABLE_STRICT_MODE_UP_TO=0x060C00"
  "QT_NO_KEYWORDS"
  "QT_NO_CONTEXTLESS_CONNECT"
)
if(WIN32)
  find_program(WINDEPLOYQT_EXECUTABLE windeployqt REQUIRED PATHS "${QT6_INSTALL_PREFIX}/bin" NO_DEFAULT_PATH)
elseif(APPLE)
  find_program(MACDEPLOYQT_EXECUTABLE macdeployqt REQUIRED PATHS "${QT6_INSTALL_PREFIX}/bin" NO_DEFAULT_PATH)
endif()

# Every target links the Qt modules it uses itself.
list(APPEND zrythm_link_libs
  zstd::libzstd_static
  Threads::Threads
  ${CMAKE_DL_LIBS}
  nlohmann_json::nlohmann_json
  nlohmann_json_schema_validator
  magic_enum::magic_enum
  zrythm::juce_libs
  backward_cpp::backward_cpp
  fmt::fmt
  scn::scn
  type_safe::type_safe
  Boost::headers
  gsl-lite::gsl-lite
  TBB::tbb
  farbot::farbot
  Au::au
  zrythm::sanitizers
)

if(ZRYTHM_WITH_JACK)
  include(FindJACK)
  list(APPEND zrythm_link_libs zrythm::jack)
endif()

# On macOS the plugin scanner ships as an app bundle nested in the Helpers
# directory of the app bundle. Its Info.plist declares it background-only,
# so that macOS does not give it a Dock icon. The path is relative to the
# root of the app bundle.
set(ZRYTHM_PLUGIN_SCANNER_BUNDLE_DIR "Contents/Helpers/plugin-scanner.app")

if(APPLE)
  find_library(FOUNDATION_LIBRARY Foundation REQUIRED)
  find_library(COCOA_LIBRARY Cocoa REQUIRED)
  find_library(APPKIT_LIBRARY AppKit REQUIRED)
  add_library(zrythm_apple_libs INTERFACE)
  target_link_libraries(zrythm_apple_libs
    INTERFACE
      ${FOUNDATION_LIBRARY}
      ${COCOA_LIBRARY}
      ${APPKIT_LIBRARY}
  )
  list(APPEND zrythm_link_libs zrythm_apple_libs)

  set(ZRYTHM_PLUGIN_SCANNER_INFO_PLIST
    "${CMAKE_BINARY_DIR}/data/platform/macos/plugin-scanner-Info.plist")
  configure_file(
    "${CMAKE_SOURCE_DIR}/data/platform/macos/plugin-scanner-Info.plist.in"
    "${ZRYTHM_PLUGIN_SCANNER_INFO_PLIST}")
endif()

configure_file(
  src/zrythm-config.h.in ${CMAKE_CURRENT_BINARY_DIR}/src/zrythm-config.h)

# Trick to automatically git-ignore any build dir
file(WRITE ${CMAKE_BINARY_DIR}/.gitignore "*")

# When using the lilv subproject, we can't use lv2ls and lv2info
find_program(LV2INFO_EXECUTABLE lv2info)

# Add subdirectories
add_subdirectory(data)

# On macOS, preserve linker search paths in the install rpath so that
# macdeployqt can find and deploy non-Qt shared libraries (e.g. libtbb)
# that are referenced via @rpath. macdeployqt resolves @rpath entries
# using the binary's LC_RPATH, which CMake would otherwise strip at
# install time. macdeployqt cleans up these rpaths after deployment.
if(APPLE)
  set(CMAKE_INSTALL_RPATH_USE_LINK_PATH ON)
endif()

# Generates attributions.json (bundled via QRC in src/frontends/gui) and
# sbom.cdx.json
# from data/dependencies.toml at configure time.
include(DependencyInventory)

add_subdirectory(src)

# qmlls keeps only the last .qmlls.build.ini workspace entry per source
# path, and src/frontends/gui declares two QML modules (Zrythm and
# ZrythmApp), so
# merge duplicate entries after Qt's deferred write of the file. Deferred
# calls run in scheduling order, and Qt's is scheduled during
# add_subdirectory(src) above.
include(MergeQmllsBuildIni)
cmake_language(DEFER CALL zrythm_merge_qmlls_build_ini_part)

# below errors out on Xcode
if(NOT XCODE)
  set(QT_NO_MISSING_CATALOG_LANGUAGE_WARNING ON)
  qt_add_translations(zrythm
    TS_FILE_DIR i18n
    MERGE_QT_TRANSLATIONS
    QT_TRANSLATION_CATALOGS qtbase
  )
  set_property(TARGET zrythm PROPERTY QT_EXCLUDE_SOURCES_FROM_TRANSLATION
    "${generated_attributions_json}"
    "${CMAKE_SOURCE_DIR}/ext/*"
    "${CMAKE_SOURCE_DIR}/.cache/CPM/*"
    "${CMAKE_SOURCE_DIR}/src/frontends/gui/resources/icons/*"
    "${CMAKE_SOURCE_DIR}/LICENSES/*"
    "${CMAKE_SOURCE_DIR}/TRADEMARKS.md"
  )
endif()

# clang-format integration
add_custom_target(clang-format-check
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/run_clang_format.py --dry-run
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    COMMENT "Running clang-format check..."
)
add_custom_target(clang-format
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/run_clang_format.py
  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
  COMMENT "Running clang-format..."
)

# Headers that custom commands generate at build time. Tools that check
# sources without building them, such as tools/run_clang_tidy.py, build
# this target first. List every header that a custom command generates.
add_custom_target(generate_headers
  DEPENDS
    ${CMAKE_BINARY_DIR}/src/structure/project/project_json_schema.h
    ${CMAKE_BINARY_DIR}/src/structure/project/clipboard_json_schema.h
    ${CMAKE_BINARY_DIR}/src/plugins/plugin_catalog_json_schema.h
)

if(ZRYTHM_TESTS)
  configure_file(${CMAKE_CURRENT_SOURCE_DIR}/CTestCustom.cmake ${CMAKE_CURRENT_BINARY_DIR} @ONLY)
  add_subdirectory(tests)
endif()
add_subdirectory(doc)

# The libraries below the GUI, and the tests that exercise them alone,
# link no target of the GUI and no Qt module that only the GUI uses. A
# target that does fails the configuration.
set(ZRYTHM_GUI_LINK_TARGETS
  zrythm_frontends_gui_lib
  zrythm_frontends_gui_qml_lib
  zrythm_docking
  zrythm_style
  Qt6::Quick
  Qt6::QuickControls2
  Qt6::Widgets
  Qt6::Svg
)
set(ZRYTHM_NON_GUI_LIBRARIES
  zrythm_utils_lib
  zrythm_dsp_lib
  zrythm_plugins_lib
  zrythm_arrangement_lib
  zrythm_structure_tracks_lib
  zrythm_structure_scenes_lib
  zrythm_structure_project_lib
  zrythm_commands_lib
  zrythm_undo_lib
  zrythm_services_lib
  zrythm_operations_lib
  zrythm_mcp_server_lib
  zrythm_frontends_mcp_lib
  zrythm_frontends_scripting_lib
  zrythm_bootstrap_lib
)

# Fails the configuration when @p target links one of
# ZRYTHM_GUI_LINK_TARGETS directly. A target named inside a generator
# expression of a link entry counts as linked, whatever its condition.
function(zrythm_assert_no_gui_links target)
  set(entries)
  foreach (property LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
    get_target_property(links "${target}" ${property})
    if (links)
      list(APPEND entries ${links})
    endif ()
  endforeach ()

  foreach (entry IN LISTS entries)
    string(
      REGEX MATCHALL
        "[A-Za-z0-9_][A-Za-z0-9_.+-]*(::[A-Za-z0-9_][A-Za-z0-9_.+-]*)*"
        names "${entry}")
    foreach (name IN LISTS names)
      set(resolved "${name}")
      while (TARGET "${resolved}")
        get_target_property(aliased "${resolved}" ALIASED_TARGET)
        if (NOT aliased)
          break ()
        endif ()
        set(resolved "${aliased}")
      endwhile ()
      if (resolved IN_LIST ZRYTHM_GUI_LINK_TARGETS)
        message(FATAL_ERROR "${target} links ${name}")
      endif ()
    endforeach ()
  endforeach ()
endfunction ()

foreach(_target IN LISTS ZRYTHM_NON_GUI_LIBRARIES)
  # A target behind a build option is absent in builds without it
  if(TARGET ${_target})
    zrythm_assert_no_gui_links(${_target})
  endif()
endforeach()
if(TARGET zrythm_bootstrap_unit_tests)
  zrythm_assert_no_gui_links(zrythm_bootstrap_unit_tests)
endif()
if(TARGET zrythm_services_unit_tests)
  zrythm_assert_no_gui_links(zrythm_services_unit_tests)
endif()
unset(_target)

#==============================================================================
# CPack / Packaging
#==============================================================================

# Identity used to sign the app bundle at install time. '-' signs ad-hoc;
# distributable builds pass a Developer ID identity at configure time.
set(APPLE_APP_CODESIGN_IDENTITY
  "-" CACHE STRING "macOS codesign identity ('-' for ad-hoc signing)")

if(WIN32)
  install(CODE "
    execute_process(
      COMMAND \"${WINDEPLOYQT_EXECUTABLE}\"
        --qmldir \"${CMAKE_BINARY_DIR}\"
        --force
        # Distributing the VC redistributable violates the GPL
        # See: https://www.gnu.org/licenses/gpl-faq.html#RedistributingWindows
        --no-compiler-runtime
        --no-system-d3d-compiler
        --no-system-dxc-compiler
        $<$<CONFIG:Debug>:--pdb>
        -qml -widgets -quick -quickwidgets
        \"\$\{CMAKE_INSTALL_PREFIX\}/bin/$<TARGET_FILE_NAME:zrythm>\"
      COMMAND_ERROR_IS_FATAL ANY
    )
  "
  COMPONENT Runtime)
elseif(APPLE)
  # Request a secure timestamp only for non-ad-hoc identities.
  set(_macos_codesign_timestamp_arg "")
  if(NOT APPLE_APP_CODESIGN_IDENTITY STREQUAL "-")
    set(_macos_codesign_timestamp_arg "$<$<NOT:$<CONFIG:Debug>>:--timestamp>")
  endif()

  install(CODE "
    set(ZRYTHM_APP_BUNDLE_DIR \"\$\{CMAKE_INSTALL_PREFIX\}/$<TARGET_BUNDLE_DIR_NAME:zrythm>\")

    # Deploy Qt dependencies without ad-hoc signing; all nested binaries
    # and the bundle are signed inside-out below.
    execute_process(
      COMMAND \"${MACDEPLOYQT_EXECUTABLE}\"
        \"\$\{ZRYTHM_APP_BUNDLE_DIR\}\"
        -qmldir=${CMAKE_BINARY_DIR}
        -always-overwrite
        -no-codesign
        \"-executable=\$\{ZRYTHM_APP_BUNDLE_DIR\}/${ZRYTHM_PLUGIN_SCANNER_BUNDLE_DIR}/Contents/MacOS/$<TARGET_FILE_NAME:plugin-scanner>\"
        \"-executable=\$\{ZRYTHM_APP_BUNDLE_DIR\}/Contents/MacOS/$<TARGET_FILE_NAME:zrythm-headless>\"
      COMMAND_ERROR_IS_FATAL ANY
    )

    set(_codesign_common_args
      --sign \"${APPLE_APP_CODESIGN_IDENTITY}\"
      --force --verbose
      $<$<NOT:$<CONFIG:Debug>>:--options;runtime>
      ${_macos_codesign_timestamp_arg}
    )

    # Sign nested shared libraries first, skipping symlinks. Every nested
    # binary location in the bundle must be listed here before the outer
    # bundle is signed; the final --verify --deep --strict check catches
    # omissions.
    file(GLOB_RECURSE _nested_libs
      \"\$\{ZRYTHM_APP_BUNDLE_DIR\}/Contents/Frameworks/*.dylib\"
      \"\$\{ZRYTHM_APP_BUNDLE_DIR\}/Contents/Frameworks/*.so\"
      \"\$\{ZRYTHM_APP_BUNDLE_DIR\}/Contents/PlugIns/*.dylib\"
      \"\$\{ZRYTHM_APP_BUNDLE_DIR\}/Contents/PlugIns/*.so\"
      \"\$\{ZRYTHM_APP_BUNDLE_DIR\}/Contents/Resources/qml/*.dylib\"
      \"\$\{ZRYTHM_APP_BUNDLE_DIR\}/Contents/Resources/qml/*.so\"
    )
    foreach(_lib \$\{_nested_libs\})
      if(NOT IS_SYMLINK \"\$\{_lib\}\")
        execute_process(
          COMMAND codesign \$\{_codesign_common_args\} \"\$\{_lib\}\"
          COMMAND_ERROR_IS_FATAL ANY
        )
      endif()
    endforeach()

    # Sign frameworks after their nested libraries.
    file(GLOB _frameworks \"\$\{ZRYTHM_APP_BUNDLE_DIR\}/Contents/Frameworks/*.framework\")
    foreach(_framework \$\{_frameworks\})
      if(NOT IS_SYMLINK \"\$\{_framework\}\")
        execute_process(
          COMMAND codesign \$\{_codesign_common_args\} \"\$\{_framework\}\"
          COMMAND_ERROR_IS_FATAL ANY
        )
      endif()
    endforeach()

    # Sign the helper executables and the nested plugin scanner bundle
    # explicitly with the app entitlements so they receive the Hardened
    # Runtime exceptions needed to load third-party plugins.
    set(_helpers
      \"\$\{ZRYTHM_APP_BUNDLE_DIR\}/${ZRYTHM_PLUGIN_SCANNER_BUNDLE_DIR}\"
      \"\$\{ZRYTHM_APP_BUNDLE_DIR\}/Contents/MacOS/$<TARGET_FILE_NAME:zrythm-headless>\"
    )
    foreach(_helper \$\{_helpers\})
      execute_process(
        COMMAND codesign
          \$\{_codesign_common_args\}
          --entitlements \"${CMAKE_SOURCE_DIR}/data/platform/macos/Zrythm.entitlements\"
          \"\$\{_helper\}\"
        COMMAND_ERROR_IS_FATAL ANY
      )
    endforeach()

    # Code sign the outer app bundle last without --deep so nested code
    # keeps its individual signatures and entitlements.
    # No need to notarize since we'll notarize the .dmg later, and it covers
    # the .app too
    execute_process(
      COMMAND codesign
        \$\{_codesign_common_args\}
        --entitlements \"${CMAKE_SOURCE_DIR}/data/platform/macos/Zrythm.entitlements\"
        \"\$\{ZRYTHM_APP_BUNDLE_DIR\}\"
      COMMAND_ERROR_IS_FATAL ANY
    )
    execute_process(
      COMMAND codesign
        --verify --deep --strict --verbose
        \"\$\{ZRYTHM_APP_BUNDLE_DIR\}\"
      COMMAND_ERROR_IS_FATAL ANY
    )
    foreach(_helper \$\{_helpers\})
      execute_process(
        COMMAND codesign --verify --strict --verbose \"\$\{_helper\}\"
        COMMAND_ERROR_IS_FATAL ANY
      )
    endforeach()
  "
  COMPONENT Runtime)
else()
  qt_generate_deploy_qml_app_script(
    TARGET zrythm
    OUTPUT_SCRIPT deploy_qml_script
    NO_UNSUPPORTED_PLATFORM_ERROR
    DEPLOY_USER_QML_MODULES_ON_UNSUPPORTED_PLATFORM
  )
  install(SCRIPT ${deploy_qml_script})
  # Deploy Wayland platform plugin (not auto-detected by Qt on XCB builds)
  if(EXISTS "${QT6_INSTALL_PREFIX}/plugins/platforms/libqwayland.so")
    install(
      FILES "${QT6_INSTALL_PREFIX}/plugins/platforms/libqwayland.so"
      DESTINATION plugins/platforms
      COMPONENT Runtime
    )
  endif()
  # The QML deploy script installs each module's qmldir and plugin only.
  # QML modules also load QML documents as loose files from their module
  # directory (dialog fallbacks, style implementations, effects), so
  # install the documents and type info from the Qt installation.
  if(EXISTS "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_QML}")
    install(
      DIRECTORY "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_QML}"
      DESTINATION .
      COMPONENT Runtime
      FILES_MATCHING
        PATTERN "*.qml"
        PATTERN "plugins.qmltypes"
    )
  endif()
  if(compiler_is_gcc)
    # bundle libstdc++
    execute_process(
      COMMAND sh -c "gcc --print-file-name=libstdc++.so"
      OUTPUT_VARIABLE _libstdcxx_path
      OUTPUT_STRIP_TRAILING_WHITESPACE
      COMMAND_ERROR_IS_FATAL ANY
    )
    get_filename_component(_libstdcxx_path "${_libstdcxx_path}" REALPATH)
    install(
      FILES "${_libstdcxx_path}"
      DESTINATION lib
      COMPONENT Runtime
      RENAME "libstdc++.so.6"
    )
  endif()
endif()

# Post-install script
install(SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/cmake/post_install.cmake)

set(CPACK_PACKAGE_NAME "Zrythm")
set(CPACK_PACKAGE_VENDOR "Alexandros Theodotou and Contributors")
set(CPACK_PACKAGE_VERSION "${ZRYTHM_PACKAGE_VERSION}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "Zrythm ${ZRYTHM_VERSION_MAJOR}.${ZRYTHM_VERSION_MINOR}")
set(CPACK_PACKAGE_CHECKSUM "MD5")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_SOURCE_DIR}/LICENSES/LicenseRef-ZrythmLicense.txt")
set(CPACK_PACKAGE_EXECUTABLES "zrythm;Zrythm")
set(CPACK_THREADS 0) # use all CPU cores

# cpack_add_component_group(Zrythm
#   DISPLAY_NAME "Zrythm"
#   DESCRIPTION "Zrythm"
#   EXPANDED
#   BOLD_TITLE
# )
include(CPackComponent)
cpack_add_component(Runtime
  DISPLAY_NAME "Zrythm Runtime"
  DESCRIPTION "Zrythm Runtime"
  REQUIRED
  # GROUP Zrythm
)
set(CPACK_COMPONENTS_ALL "Runtime")
if(CMAKE_BUILD_TYPE STREQUAL "Release")
  set(CPACK_STRIP_FILES ON)
endif()

if(WIN32)
  if(CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "ARM64EC")
    # Distinguish ARM64EC packages from x64 ones (win64 by default)
    set(CPACK_SYSTEM_NAME "win-arm64ec")
    # Native ARM64 installer: plain "x64" (CPack's default) makes Inno Setup
    # refuse to run on Windows on ARM
    set(CPACK_INNOSETUP_ARCHITECTURE "arm64")
  else()
    # Allow the x64 installer to run on Windows on ARM under x64 emulation;
    # plain "x64" excludes ARM64 machines
    set(CPACK_INNOSETUP_SETUP_ArchitecturesAllowed "x64compatible")
    set(CPACK_INNOSETUP_SETUP_ArchitecturesInstallIn64BitMode "x64compatible")
  endif()
  if(MAGICK_EXECUTABLE)
    # Installer banner
    set(CPACK_PACKAGE_ICON "${ZRYTHM_BMP_FILE}")
  endif()
elseif(APPLE)
  set(CPACK_SYSTEM_NAME "MacOS")
  set(CPACK_PACKAGE_ICON "${ZRYTHM_ICNS_FILE_PATH}")
else()
  # Distinguish x86_64 and aarch64 AppImages
  set(CPACK_SYSTEM_NAME "Linux-${CMAKE_SYSTEM_PROCESSOR}")
  set(CPACK_PACKAGE_ICON "org.zrythm.Zrythm.png")
endif()

# -- Generator-specific options --

# AppImage generator (GNU/Linux)
set(CPACK_APPIMAGE_DESKTOP_FILE "org.zrythm.Zrythm.desktop")
set(CPACK_PRE_BUILD_SCRIPTS "${CMAKE_SOURCE_DIR}/cmake/cpack_pre_build.cmake")

# DragNDrop generator (MacOS)
set(CPACK_DMG_SLA_USE_RESOURCE_FILE_LICENSE ON)
set(CPACK_DMG_DS_STORE_SETUP_SCRIPT "${CMAKE_SOURCE_DIR}/data/platform/macos/dmg_setup.scpt")
set(CPACK_DMG_BACKGROUND_IMAGE "${CMAKE_SOURCE_DIR}/data/platform/macos/dmg_background_512.png")

# INNO Setup generator (Windows)
set(CPACK_INNOSETUP_USE_MODERN_WIZARD ON)
set(CPACK_INNOSETUP_ICON_FILE "${ZRYTHM_ICO_FILE}")
set(CPACK_INNOSETUP_LANGUAGES "english;brazilianPortuguese;catalan;french;german;hebrew;italian;japanese;norwegian;polish;portuguese;russian;spanish;turkish;ukrainian")
set(CPACK_INNOSETUP_RUN_EXECUTABLES "zrythm")
list(APPEND CPACK_PRE_BUILD_SCRIPTS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/windows_codesign_pre_build.cmake")
set(CPACK_PROJECT_CONFIG_FILE "${CMAKE_CURRENT_SOURCE_DIR}/cmake/windows_codesign_project_config.cmake")

include(CPack) # must be included after specifying the CPACK_ variables
