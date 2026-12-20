# SPDX-FileCopyrightText: © 2024-2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

target_sources(zrythm_frontends_gui_lib
  PRIVATE
    action_controller.cpp
    arranger_object_creator.cpp
    arranger_object_controller.cpp
    chord_pad_bank_controller.cpp
    chord_preset_manager.cpp
    clip_controller.cpp
    cursor_manager.cpp
    curve_preset.cpp
    device_manager.cpp
    file_importer.cpp
    file_system_model.cpp
    gesture_controller.cpp
    mcp_settings_controller.cpp
    modular_project_model.cpp
    notification.cpp
    notification_center.cpp
    notification_model.cpp
    offscreen_qml_scene.cpp
    operation_reporter.cpp
    os_clipboard.cpp
    parameter_controller.cpp
    plugin_importer.cpp
    plugin_controller.cpp
    port_connection_controller.cpp
    project_exporter.cpp
    project_info.cpp
    project_manager.cpp
    project_session.cpp
    project_templates_model.cpp
    qt_plugin_host_window.cpp
    # realtime_property.h
    recent_projects_model.cpp
    script_runner.cpp
    selection_source.cpp
    resource_manager.cpp
    track_collection_controller.cpp
    track_controller.cpp
    translation_manager.cpp
    transport_controller.cpp
    ui.cpp
    xdg_desktop_portal.cpp
    unified_proxy_model.cpp
    editor_arranger_objects_model.cpp
    editor_function_registry.cpp
    timeline_arranger_objects_model.cpp
    x11_plugin_host_window.cpp
    zrythm_application.cpp
  PUBLIC
    FILE_SET HEADERS
    # The set already has frontends/gui/qquick as its base directory, so
    # the base directory of these headers is given explicitly
    BASE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}"
    FILES
      action_controller.h
      arranger_object_creator.h
      arranger_object_controller.h
      chord_pad_bank_controller.h
      chord_preset_manager.h
      clip_controller.h
      cursor_manager.h
      curve_preset.h
      device_manager.h
      file_importer.h
      file_system_model.h
      gesture_controller.h
      global_state.h
      mcp_settings_controller.h
      modular_project_model.h
      notification.h
      notification_center.h
      notification_model.h
      offscreen_qml_scene.h
      operation_reporter.h
      os_clipboard.h
      parameter_controller.h
      plugin_importer.h
      plugin_controller.h
      port_connection_controller.h
      preset_popup_controller.h
      project_exporter.h
      project_info.h
      project_manager.h
      project_session.h
      project_templates_model.h
      qt_plugin_host_window.h
      recent_projects_model.h
      script_runner.h
      selection_source.h
      resource_manager.h
      track_collection_controller.h
      track_controller.h
      translation_manager.h
      transport_controller.h
      ui.h
      xdg_desktop_portal.h
      unified_proxy_model.h
      editor_arranger_objects_model.h
      editor_function_registry.h
      timeline_arranger_objects_model.h
      x11_plugin_host_window.h
      zrythm_application.h
)

# X11 headers define macros like None/Bool/Status that break other
# translation units when unity builds batch this file together with them.
# zrythm_frontends_gui_lib is created in src/, a different directory scope than this
# file, so the property must be set in the target's scope via TARGET_DIRECTORY
# (per CMake docs: source file properties are only visible to targets added in
# the same directory).
set_source_files_properties(
  x11_plugin_host_window.cpp
  TARGET_DIRECTORY zrythm_frontends_gui_lib
  PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON
)

add_subdirectory(io)
# add_subdirectory(gtk_widgets) # TODO delete eventually
