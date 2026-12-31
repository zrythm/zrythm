# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

qt_add_library(zrythm_operations_lib STATIC)

target_sources(zrythm_operations_lib
  PRIVATE
    app_operations.cpp
    arranger_object_operations.cpp
    arranger_object_queries.cpp
    arranger_operations.cpp
    builtin_operations.cpp
    chord_pad_operations.cpp
    clipboard_operations.cpp
    history_operations.cpp
    import_operations.cpp
    job.cpp
    job_operations.cpp
    operation_dispatcher.cpp
    operation_environment.cpp
    operation_report_json.cpp
    parameter_operations.cpp
    plugin_operations.cpp
    port_connection_operations.cpp
    project_operations.cpp
    registry_dump.cpp
    selection_operations.cpp
    track_operations.cpp
    transport_operations.cpp
    transaction_operations.cpp
    transaction_tracker.cpp
  PUBLIC
    FILE_SET HEADERS
    BASE_DIRS ".."
    FILES
      app_operations.h
      arranger_object_operations.h
      arranger_object_kinds.h
      arranger_object_queries.h
      arranger_operations.h
      builtin_operations.h
      chord_pad_operations.h
      clipboard_operations.h
      history_operations.h
      import_operations.h
      job.h
      job_operations.h
      operation.h
      operation_context.h
      operation_dispatcher.h
      operation_environment.h
      operation_registry.h
      operation_report_json.h
      pagination.h
      param_types.h
      parameter_operations.h
      plugin_operations.h
      port_connection_operations.h
      project_operations.h
      registry_dump.h
      selection_operations.h
      track_operations.h
      transport_operations.h
      transaction_operations.h
      transaction_tracker.h
      typed_operation.h
)

set_target_properties(zrythm_operations_lib PROPERTIES
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
  VERIFY_INTERFACE_HEADER_SETS ${ZRYTHM_VERIFY_INTERFACE_HEADER_SETS}
)

zrythm_target_reuse_precompile_headers(zrythm_operations_lib zrythm_undo_lib)

target_link_libraries(zrythm_operations_lib
  PUBLIC
    ${zrythm_link_libs}
    zrythm_arrangement_lib
    zrythm_commands_lib
    zrythm_dsp_lib
    zrythm_services_lib
    zrythm_structure_project_lib
    zrythm_structure_scenes_lib
    zrythm_structure_tracks_lib
    zrythm_undo_lib
    zrythm::include_dirs
    zrythm::all_compile_options
    Qt6::Core
    Qt6::Gui
)

qt_add_qml_module(zrythm_operations_lib
  URI ZrythmOperations
  VERSION 1.0
  OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/ZrythmOperations
)
set_target_properties(zrythm_operations_libplugin PROPERTIES DISABLE_PRECOMPILE_HEADERS ON)
