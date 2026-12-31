# SPDX-FileCopyrightText: © 2024-2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

# =============================================================================
# Resources & QML
# =============================================================================

qt_add_executable(zrythm WIN32 MACOSX_BUNDLE)

set(_build_datetime "")
if(APPLE)
  execute_process(
    COMMAND date "+%Y.%m.%d.%H%M"
    OUTPUT_VARIABLE _build_datetime
    OUTPUT_STRIP_TRAILING_WHITESPACE
  )
endif()

set_target_properties(zrythm PROPERTIES
  # note: separate variables by \n
  VS_DEBUGGER_ENVIRONMENT "ZRYTHM_SAMPLES_PATH=${CMAKE_SOURCE_DIR}/data/samples\nG_DEBUG=fatal_criticals"
  # note: separate variables by ;
  XCODE_SCHEME_ENVIRONMENT "ZRYTHM_SAMPLES_PATH=${CMAKE_SOURCE_DIR}/data/samples;G_DEBUG=fatal_criticals"
  MACOSX_BUNDLE_BUNDLE_NAME "Zrythm"
  MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/data/platform/macos/Info.plist.in"
  MACOSX_BUNDLE_GUI_IDENTIFIER "${bundle_identifier}"
  MACOSX_BUNDLE_ICON_FILE "${ZRYTHM_ICNS_FILE_NAME}"
  MACOSX_BUNDLE_BUNDLE_VERSION "${_build_datetime}" # build identifier
  MACOSX_BUNDLE_SHORT_VERSION_STRING "${ZRYTHM_VERSION_MAJOR}.${ZRYTHM_VERSION_MINOR}.${ZRYTHM_VERSION_PATCH}" # actual x.x.x version (no extra numbers allowed)
  MACOSX_BUNDLE_COPYRIGHT "© ${copyright_years} ${copyright_name}"
  XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS "${CMAKE_SOURCE_DIR}/data/platform/macos/Zrythm.entitlements"
  MACOSX_BUNDLE TRUE
  WIN32_EXECUTABLE TRUE
  UNITY_BUILD OFF # unity build is not supported by auto-generated Qt files
)

if(WIN32)
  # Copy all required DLLs and resources into the binary output directory
  # (needed to debug or run the test suite)
  add_custom_command(TARGET zrythm POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy -t $<TARGET_FILE_DIR:zrythm> $<TARGET_RUNTIME_DLLS:zrythm>
    COMMAND "${WINDEPLOYQT_EXECUTABLE}"
      --qmldir "${CMAKE_BINARY_DIR}"
      --pdb --force
      # The x64 CRT that windeployqt copies breaks C++ exception handling in
      # ARM64EC binaries (the ARM64X CRT in System32 must be used instead).
      # Distributing the VC redistributable also violates the GPL.
      # See: https://www.gnu.org/licenses/gpl-faq.html#RedistributingWindows
      --no-compiler-runtime
      -qml -widgets -quick -quickwidgets -test
      # The test binaries start QGuiApplication on the offscreen platform,
      # which windeployqt does not deploy by default.
      --include-plugins qoffscreen
      $<TARGET_FILE:zrythm>
    COMMAND_EXPAND_LISTS
  )
elseif(APPLE)
  # Copy required executables for debugging
  add_custom_command(TARGET zrythm POST_BUILD
    # The plugin scanner is an app bundle nested in Helpers
    COMMAND ${CMAKE_COMMAND} -E make_directory
      "$<TARGET_BUNDLE_DIR:zrythm>/${ZRYTHM_PLUGIN_SCANNER_BUNDLE_DIR}/Contents/MacOS"
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:plugin-scanner>
      "$<TARGET_BUNDLE_DIR:zrythm>/${ZRYTHM_PLUGIN_SCANNER_BUNDLE_DIR}/Contents/MacOS"
    COMMAND ${CMAKE_COMMAND} -E copy "${ZRYTHM_PLUGIN_SCANNER_INFO_PLIST}"
      "$<TARGET_BUNDLE_DIR:zrythm>/${ZRYTHM_PLUGIN_SCANNER_BUNDLE_DIR}/Contents/Info.plist"
    # The application looks for the LV2 spec bundles in the Resources
    # directory of its bundle, and only the install step puts them
    # there. Copy them into the bundle of the build tree so the tests
    # can run before packaging.
    COMMAND ${CMAKE_COMMAND} -E copy_directory
      "${lv2_RES_DIRS}/lv2"
      "$<TARGET_BUNDLE_CONTENT_DIR:zrythm>/Resources/lv2-specs"
    COMMAND_EXPAND_LISTS
  )
endif()

# add_subdirectory(resources)

# Generate language map for config.js
include(ComputeTranslationStats)
compute_translation_stats(language_stats)
set(language_map_entries)
foreach(lang_entry ${language_stats})
  string(REPLACE "|" ";" entry_parts ${lang_entry})
  list(GET entry_parts 0 lang_code)
  list(GET entry_parts 1 lang_name)
  list(GET entry_parts 2 lang_percent)
  string(APPEND language_map_entries "    \"${lang_code}\": { name: \"${lang_name}\", percent: ${lang_percent} },\n")
endforeach()
set(LANGUAGE_MAP_STRING "${language_map_entries}")

configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/js/config.js.in"
  "${CMAKE_CURRENT_BINARY_DIR}/js/config.js"
)

set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/js/config.js"
  DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
  PROPERTIES QT_RESOURCE_ALIAS "config.js"
  )

# Icons
set(icon_dirs
  arena gnome-builder gnome-icon-library fork-awesome font-awesome
  fluentui jam-icons box-icons iconpark iconoir material-design
  untitled-ui css.gg codicons lucide zrythm-dark noto-glyphs
)

set(icon_files)
foreach(dir ${icon_dirs})
  file(GLOB_RECURSE icons "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/${dir}/*.svg" "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/${dir}/*.png")
  foreach(icon ${icons})
    get_filename_component(icon_name ${icon} NAME)
    set(icon_alias "icons/${dir}/${icon_name}")
    set_source_files_properties(${icon}
      DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
      PROPERTIES QT_RESOURCE_ALIAS ${icon_alias}
      )
    list(APPEND icon_files ${icon})
  endforeach()
endforeach()

# font files
set(font_filepaths
  ${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/NotoSans/NotoSans-VariableFont_wdth_wght.ttf
  ${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/NotoSans/NotoSans-Italic-VariableFont_wdth_wght.ttf
  ${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Noto_Sans_Arabic/NotoSansArabic-VariableFont_wdth_wght.ttf
  ${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Noto_Sans_Hebrew/NotoSansHebrew-VariableFont_wdth_wght.ttf
  ${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Noto_Sans_Symbols/NotoSansSymbols-VariableFont_wght.ttf
  ${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Noto_Sans_Symbols_2/NotoSansSymbols2-Regular.ttf
  ${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Noto_Sans_Thai/NotoSansThai-VariableFont_wdth_wght.ttf
  ${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Noto_Sans_KR/NotoSansKR-VariableFont_wght.ttf
  ${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Noto_Sans_SC/NotoSansSC-VariableFont_wght.ttf
  ${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Noto_Sans_TC/NotoSansTC-VariableFont_wght.ttf
)
set(font_files)
foreach(font_filepath ${font_filepaths})
  get_filename_component(font_name ${font_filepath} NAME)
  set_source_files_properties(${font_filepath}
    DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    PROPERTIES QT_RESOURCE_ALIAS "fonts/${font_name}"
    )
  list(APPEND font_files ${font_filepath})
endforeach()

# License files
set(license_files)
file(GLOB_RECURSE licenses "${CMAKE_SOURCE_DIR}/LICENSES/*.txt")
foreach(license ${licenses})
  get_filename_component(license_name ${license} NAME)
  set(license_alias "licenses/${license_name}")
  set_source_files_properties(${license}
    DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    PROPERTIES QT_RESOURCE_ALIAS ${license_alias}
    )
  list(APPEND license_files ${license})
endforeach()
# Runtime-only license texts for external dependencies (not used by in-repo
# files, so not part of the REUSE set). Adding a text goes together with a
# manifest edit (the text is only referenced from there), and the manifest
# is in CMAKE_CONFIGURE_DEPENDS, which re-runs this glob at the next build.
file(GLOB runtime_licenses "${CMAKE_SOURCE_DIR}/data/licenses/*.txt")
foreach(license ${runtime_licenses})
  get_filename_component(license_name ${license} NAME)
  set(license_alias "licenses/${license_name}")
  set_source_files_properties(${license}
    DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    PROPERTIES QT_RESOURCE_ALIAS ${license_alias}
    )
  list(APPEND license_files ${license})
endforeach()
# Both directories above map into the same "licenses/" resource prefix: a
# file name present in both would produce a duplicate resource alias.
set(license_file_names)
foreach(license ${license_files})
  get_filename_component(license_name ${license} NAME)
  if(license_name IN_LIST license_file_names)
    message(FATAL_ERROR
      "license file name exists in both LICENSES/ and data/licenses/: ${license_name}")
  endif()
  list(APPEND license_file_names ${license_name})
endforeach()
set_source_files_properties("${CMAKE_SOURCE_DIR}/TRADEMARKS.md"
  DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
  PROPERTIES QT_RESOURCE_ALIAS "licenses/TRADEMARKS.md"
  )
list(APPEND license_files "${CMAKE_SOURCE_DIR}/TRADEMARKS.md")
set_source_files_properties("${generated_attributions_json}"
  DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
  PROPERTIES QT_RESOURCE_ALIAS "licenses/attributions.json"
  )
list(APPEND license_files "${generated_attributions_json}")

set(rel_qml_file_paths
  components/basic/ActionRowGroup.qml
  components/basic/AmountBar.qml
  components/basic/ChannelStateButton.qml
  components/basic/DestructiveButton.qml
  components/basic/DropAreaBase.qml
  components/basic/EditableLabel.qml
  components/basic/EditableValueDisplay.qml
  components/basic/ExpanderBox.qml
  components/basic/Knob.qml
  components/basic/LinkedButtons.qml
  components/basic/MenuButton.qml
  components/basic/PlaceholderPage.qml
  components/basic/PresetBrowserPopup.qml
  components/basic/PresetListPopup.qml
  components/basic/PresetSelector.qml
  components/basic/ResizeHandle.qml
  components/basic/RotatedLabel.qml
  components/basic/ScrubbableValueSegment.qml
  components/basic/ZrythmFilePicker.qml
  components/basic/ZrythmPreferencesPage.qml
  components/basic/ZrythmResizablePanel.qml
  components/basic/ZrythmSearchField.qml
  components/basic/SplitButton.qml
  components/basic/StatusBar.qml
  components/basic/StatusBarText.qml
  components/basic/WarpDragArea.qml
  components/basic/ZrythmToolBar.qml
  components/docking/ArrangementPanel.qml
  components/docking/ClipEditorPanel.qml
  components/docking/ProjectDockWorkspace.qml
  components/docking/TrackInspectorPanel.qml
  components/dragndrop/AutoDragItem.qml
  components/dragndrop/DescriptorDragItem.qml
  components/dragndrop/PluginDragItem.qml
  components/arranger/AudioClipContent.qml
  components/arranger/AudioClipView.qml
  components/arranger/AutomationArranger.qml
  components/arranger/AutomationPointView.qml
  components/arranger/AutomationClipContent.qml
  components/arranger/AutomationClipView.qml
  components/arranger/Arranger.qml
  components/arranger/ArrangerAutoScroller.qml
  components/arranger/ArrangerCutLine.qml
  components/arranger/AudioArranger.qml
  components/arranger/ArrangerObjectBaseView.qml
  components/arranger/ArrangerObjectContextMenu.qml
  components/arranger/ArrangerDragState.qml
  components/arranger/ArrangerObjectLoader.qml
  components/arranger/ArrangerPlayhead.qml
  components/arranger/ArrangerSelectionRectangle.qml
  components/arranger/ChordClipContent.qml
  components/arranger/ChordClipView.qml
  components/arranger/FileDropFeedback.qml
  components/arranger/HorizontalZoomOverlay.qml
  components/arranger/MarkerView.qml
  components/arranger/MidiArranger.qml
  components/arranger/MidiNoteView.qml
  components/arranger/MidiClipContent.qml
  components/arranger/MidiClipView.qml
  components/arranger/ClipBaseView.qml
  components/arranger/PluginDropFeedback.qml
  components/arranger/ScaleObjectView.qml
  components/arranger/TempoMapArranger.qml
  components/arranger/TempoObjectView.qml
  components/arranger/Timeline.qml
  components/arranger/TimelineMinimap.qml
  components/arranger/TimeSignatureObjectView.qml
  components/arranger/VelocityArranger.qml
  components/arranger/VelocityBarView.qml
  components/arranger/ChordObjectView.qml
  components/arranger/ChordArranger.qml
  components/dialogs/ProgressDialog.qml
  components/dialogs/ProgressDialogWithFuture.qml
  components/dialogs/FunctionDialog.qml
  components/dialogs/FunctionParameterControl.qml
  components/dialogs/SaveAsDialog.qml
  components/editors/AudioEditorPane.qml
  components/editors/AudioTransformStackPanel.qml
  components/editors/AutomationEditorPane.qml
  components/editors/ClipEditorGrid.qml
  components/editors/MidiEditorPane.qml
  components/editors/ChordEditorPane.qml
  components/editors/PianoRollKeys.qml
  components/editors/ChordRowLabels.qml
  components/modular/AdsrModulatorEditor.qml
  components/modular/EnvelopeFollowerModulatorEditor.qml
  components/modular/LfoModulatorEditor.qml
  components/modular/MacroModulatorEditor.qml
  components/modular/MathModulatorEditor.qml
  components/modular/ModularCanvas.qml
  components/modular/ModularConnection.qml
  components/modular/ModularGrid.qml
  components/modular/ModularMinimap.qml
  components/modular/ModularNode.qml
  components/modular/ModularView.qml
  components/preferences/PreferencesAdvancedPage.qml
  components/preferences/PreferencesAppearancePage.qml
  components/preferences/PreferencesEditingPage.qml
  components/preferences/PreferencesIntegrationsPage.qml
  components/preferences/PreferencesPathListEditorDialog.qml
  components/preferences/PreferencesPlaybackMixingPage.qml
  components/preferences/PreferencesPluginsPage.qml
  components/preferences/PreferencesSearchResultsPage.qml
  components/AboutDialog.qml
  components/AboutThirdPartyLicensesPage.qml
  components/ActionRow.qml
  components/AutomationTracksListView.qml
  components/MainToolbar.qml
  components/BalanceControl.qml
  components/ChannelView.qml
  components/ChannelSendControls.qml
  components/ChannelSendsPanel.qml
  components/ChordPadPanel.qml
  components/ChordSelectorDialog.qml
  components/ClipLaunchButton.qml
  components/ClipLauncherView.qml
  components/ClipSlotView.qml
  components/ColorPickerPopover.qml
  components/DspLoadIndicator.qml
  components/EditableSlider.qml
  components/EventActivityIndicator.qml
  components/FaderButtons.qml
  components/FaderControl.qml
  components/FaderReadouts.qml
  components/FileBrowserPage.qml
  components/GenericPluginEditorWindow.qml
  components/MainMenuBar.qml
  components/Meter.qml
  components/MetronomeSplitButton.qml
  components/MixerSectionMetrics.qml
  components/MixerView.qml
  components/MonitorSection.qml
  components/NotificationArea.qml
  components/NotificationCenterButton.qml
  components/NotificationCenterPopover.qml
  components/PlayheadTriangle.qml
  components/PluginBrowserPage.qml
  components/PluginInspectorPage.qml
  components/PluginParameterListView.qml
  components/PluginSelectionModel.qml
  components/PluginSlotList.qml
  components/PluginSlotView.qml
  components/PluginWindowHeaderBar.qml
  components/RecordSplitButton.qml
  components/RecordingIndicator.qml
  components/Ruler.qml
  components/LoadController.qml
  components/SaveController.qml
  components/ScaleSelectorDialog.qml
  components/SelectionFeed.qml
  components/SnapGridButton.qml
  components/SpectrumAnalyzer.qml
  components/TempoMapLaneHeader.qml
  components/TempoMapLegend.qml
  components/ToolBox.qml
  components/TracklistDropArea.qml
  components/TracklistHeader.qml
  components/TracklistView.qml
  components/TrackInspectorPage.qml
  components/TrackMeters.qml
  components/TrackRouteControl.qml
  components/TrackSelectionModel.qml
  components/TrackView.qml
  components/TransportControls.qml
  components/ThemeSettingsController.qml
  components/UndoSplitButton.qml
  components/ViewContext.qml
  components/WaveformViewer.qml
  Greeter.qml
  DemoView.qml
  utils/AudioTransformKindColors.qml
  utils/DragUtils.qml
  utils/SelectionTracker.qml
  utils/TrackColors.qml
  utils/TrackIcons.qml
  views/ExportDialog.qml
  views/PreferencesDialog.qml
  views/ProjectWindow.qml
)
set(qml_file_paths)
foreach(qml_file_path ${rel_qml_file_paths})
  set(qml_abs_file_path "${CMAKE_CURRENT_SOURCE_DIR}/qml/${qml_file_path}")
  set_source_files_properties(${qml_abs_file_path}
    DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    PROPERTIES QT_RESOURCE_ALIAS "${qml_file_path}"
    )
  list(APPEND qml_file_paths ${qml_abs_file_path})
endforeach()

# Singleton types defined in QML need to have this
# see https://doc.qt.io/qt-6/cmake-source-file-property-qt-qml-singleton-type.html
set_source_files_properties(
  ${CMAKE_CURRENT_SOURCE_DIR}/qml/utils/AudioTransformKindColors.qml
  ${CMAKE_CURRENT_SOURCE_DIR}/qml/utils/DragUtils.qml
  ${CMAKE_CURRENT_SOURCE_DIR}/qml/utils/TrackColors.qml
  ${CMAKE_CURRENT_SOURCE_DIR}/qml/utils/TrackIcons.qml
  PROPERTIES QT_QML_SINGLETON_TYPE TRUE
)

add_subdirectory(qml)
add_subdirectory(qquick)

add_subdirectory(backend)
# temporarily keep old dsp classes here and slowly drop non-dsp dependencies
# and move to src/dsp
add_subdirectory(dsp)

target_include_directories(zrythm_frontends_gui_lib
  PUBLIC
    # C++ headers in SOURCES below must be available as toplevel includes
    # https://bugreports.qt.io/browse/QTBUG-87221
    ${CMAKE_CURRENT_SOURCE_DIR}/backend
    ${CMAKE_CURRENT_SOURCE_DIR}/qquick
)

qt_add_library(zrythm_frontends_gui_qml_lib STATIC)

qt_add_qml_module(zrythm_frontends_gui_qml_lib
  URI Zrythm
  VERSION 1.0
  DEPENDENCIES
    QtCore # Needed for QAbstractItemModel-derived types
    CanvasPainter # This has no effect at the moment
  IMPORTS
    TARGET zrythm_utils_lib
    TARGET zrythm_dsp_lib
    TARGET zrythm_bootstrap_lib
    TARGET zrythm_arrangement_lib
    TARGET zrythm_plugins_lib
    TARGET zrythm_structure_tracks_lib
    TARGET zrythm_structure_scenes_lib
    TARGET zrythm_structure_project_lib
    TARGET zrythm_commands_lib
    TARGET zrythm_undo_lib
    TARGET zrythm_operations_lib
    TARGET zrythm_frontends_gui_lib
    TARGET zrythm_docking
    TARGET zrythm_style
    TARGET zrythm_frontends_mcp_lib
  OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/Zrythm
  QML_FILES
    ${qml_file_paths}
    ${CMAKE_CURRENT_BINARY_DIR}/js/config.js
  RESOURCES
    ${icon_files}
    ${license_files}

  # compile qml files listed in QML_FILES to C++ using qmltc
  # (currently cannot extend QtQuick Controls directly)
  # ENABLE_TYPE_COMPILER
)
set_target_properties(zrythm_frontends_gui_qml_libplugin PROPERTIES DISABLE_PRECOMPILE_HEADERS ON)

# Qt Quick Controls style configuration. Qt only reads this file from the
# qrc root (":/qtquickcontrols2.conf"), so it must not be added via the QML
# module's RESOURCES (those are prefixed with "/qt/qml/Zrythm")
qt_add_resources(zrythm_frontends_gui_qml_lib "qtquickcontrols2_conf"
  PREFIX "/"
  BASE "${CMAKE_CURRENT_SOURCE_DIR}/resources"
  FILES "${CMAKE_CURRENT_SOURCE_DIR}/resources/qtquickcontrols2.conf"
)

# Window icon PNG sizes, rendered from the SVG at build time. Window
# managers pick one of the rasters a QIcon provides, so serving the
# common sizes directly gives them ready images instead of an
# on-the-spot rasterization of the 800x800 artwork.
add_subdirectory(render-icon)
set(_rendered_icon_dir "${CMAKE_CURRENT_BINARY_DIR}/rendered-icons/zrythm-dark/png")
set(_rendered_icon_sizes 16 22 24 32 48 64 128 256)
set(_rendered_icon_files)
foreach(_size ${_rendered_icon_sizes})
  list(APPEND _rendered_icon_files "${_rendered_icon_dir}/zrythm-${_size}.png")
endforeach()
add_custom_command(
  OUTPUT ${_rendered_icon_files}
  COMMAND $<TARGET_FILE:render-icon>
          "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/zrythm-dark/scalable/apps/zrythm.svg"
          "${_rendered_icon_dir}"
          ${_rendered_icon_sizes}
  DEPENDS render-icon
          "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/zrythm-dark/scalable/apps/zrythm.svg"
  COMMENT "Rendering window icon PNG sizes"
  VERBATIM
)
foreach(_rendered_icon ${_rendered_icon_files})
  get_filename_component(_rendered_icon_name ${_rendered_icon} NAME)
  set_source_files_properties(${_rendered_icon}
    DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    PROPERTIES QT_RESOURCE_ALIAS "icons/zrythm-dark/png/${_rendered_icon_name}"
  )
endforeach()
qt_add_resources(zrythm_frontends_gui_qml_lib "rendered_window_icons"
  PREFIX "/qt/qml/Zrythm"
  FILES ${_rendered_icon_files}
)

if(OS_GNU)
  # Install the app icon as scalable artwork and as a 256 pixel raster
  install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/zrythm-dark/scalable/apps/zrythm.svg"
    RENAME "org.zrythm.Zrythm.svg"
    DESTINATION "share/icons/hicolor/scalable/apps"
    COMPONENT Runtime
  )
  install(FILES "${_rendered_icon_dir}/zrythm-256.png"
    RENAME "org.zrythm.Zrythm.png"
    DESTINATION "share/icons/hicolor/256x256/apps"
    COMPONENT Runtime
  )
endif()

target_link_libraries(zrythm_frontends_gui_qml_lib
  PUBLIC
    zrythm_utils_lib
    zrythm_dsp_lib
    zrythm_bootstrap_lib
    zrythm_arrangement_lib
    zrythm_plugins_lib
    zrythm_structure_tracks_lib
    zrythm_structure_scenes_lib
    zrythm_structure_project_lib
    zrythm_commands_lib
    zrythm_undo_lib
    zrythm_frontends_gui_lib
    zrythm_docking
    zrythm_style
)

qt_add_qml_module(zrythm
  URI ZrythmApp
  VERSION 1.0
  IMPORTS
    TARGET zrythm_frontends_gui_qml_lib
)

# The fonts are resources of the C++ library: its bundled_fonts unit
# loads them from ":/qt/qml/Zrythm/fonts/", and Qt links the resources
# of a static library into every executable that links the library.
# Each font is a separate resource so that no generated source file
# holds more than one font (MSVC C1060).
set(_font_index 0)
foreach(_font ${font_files})
  qt_add_resources(zrythm_frontends_gui_lib "bundled_font_${_font_index}"
    PREFIX "/qt/qml/Zrythm"
    FILES ${_font}
  )
  math(EXPR _font_index "${_font_index} + 1")
endforeach()
