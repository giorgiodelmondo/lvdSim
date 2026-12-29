# SPDX-License-Identifier: GPL-3.0-or-later
if(NOT TARGET lvdtools)
    message(FATAL_ERROR "LVDSIM_BUILD_GUI needs LVDSIM_BUILD_TOOLS=ON")
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Test)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

add_library(lvdgui_wave STATIC
    wave/view_state.cpp
    wave/row_source.cpp
    wave/tile_geometry.cpp
    wave/painter_renderer.cpp
    wave/tile_cache.cpp
    wave/render_policy.cpp
    wave/wave_widget.cpp
    wave/wave_widget_arrange.cpp
    wave/wave_widget_search.cpp
    wave/wave_widget_view.cpp
    wave/wave_widget_rows.cpp
    wave/wave_export.cpp
    wave/find_value_dialog.cpp
    wave/wave_widget_derived.cpp
    wave/expression_dialog.cpp
    wave/compare_dialog.cpp
    wave/list_model.cpp
    wave/list_window.cpp
    wave/memory_model.cpp
    wave/memory_window.cpp
    wave/signal_mime.cpp
    wave/analog_settings_dialog.cpp
    wave/row_height_dialog.cpp
    wave/wave_widget_height.cpp
    wave/res/wave_bars.qrc
    wave/wave_toolbar.cpp
    wave/icons.cpp)
target_include_directories(lvdgui_wave PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(lvdgui_wave PUBLIC lvd::wave Qt6::Core Qt6::Gui Qt6::Widgets)
include(rhi/rhi.cmake)
lvd_add_rhi(lvdgui_wave)
lvd_target_warnings(lvdgui_wave)

add_library(lvdgui_app STATIC
    sim/output_filter.cpp
    sim/nvc_session.cpp
    sim/nvc_tool.cpp
    sim/tool_text.cpp
    sim/parsers/json_replies.cpp
    sim/parsers/report_lines.cpp
    sim/parsers/object_replies.cpp
    sim/parsers/memory_replies.cpp
    sim/shell_queries.cpp
    sim/value_text.cpp
    sim/parsers/vhdl_aggregate.cpp
    app/line_breakpoints.cpp
    app/condition_list.cpp
    app/breakpoint_dialogs.cpp
    app/force_commands.cpp
    app/force_dialogs.cpp
    app/forces_pane.cpp
    app/watch_pane.cpp
    app/source_names.cpp
    app/call_stack_pane.cpp
    app/locals_pane.cpp
    app/console_text.cpp
    app/console_history.cpp
    app/console_completer.cpp
    app/console_input.cpp
    app/transcript_widget.cpp
    app/objects_pane.cpp
    app/objects_pane_live.cpp
    app/port_icons.cpp
    app/library_pane.cpp
    app/structure_pane.cpp
    app/processes_pane.cpp
    app/breakpoint_pane.cpp
    app/source_pane.cpp
    app/declaration_locator.cpp
    app/unit_source.cpp
    app/coverage_pane.cpp
    app/compile_libs_dialog.cpp
    app/dialog_parts.cpp
    app/generics_table.cpp
    app/unit_finder.cpp
    app/start_sim_dialog.cpp
    app/compile_job.cpp
    app/compile_dialog.cpp
    app/library_dialog.cpp
    app/design_flow.cpp
    app/palette_repair.cpp
    app/portable_mode.cpp
    app/vhdl_highlighter.cpp
    app/verilog_tokens.cpp
    app/about_info.cpp
    app/about_dialog.cpp
    app/document_viewer.cpp
    app/gui_options.cpp
    app/startup_actions.cpp
    app/sim_window.cpp
    app/sim_inspector.cpp
    app/sim_window_coverage.cpp
    app/sim_window_source.cpp
    app/sim_window_wave_setup.cpp
    app/sim_window_wavefile.cpp
    app/sim_window_wave_restore.cpp
    app/sim_window_log.cpp
    app/log_names.cpp
    app/wave_file.cpp
    app/sim_window_help.cpp
    app/file_writer.cpp
    app/project_session.cpp
    app/project_dialogs.cpp
    app/project_pane.cpp
    app/problems_pane.cpp
    app/regression_pane.cpp
    app/sim_window_project.cpp)
# The version shown by --version and Help > About, from project(VERSION).
set_source_files_properties(app/about_info.cpp PROPERTIES
    COMPILE_DEFINITIONS LVDSIM_GUI_VERSION="${PROJECT_VERSION}")
target_include_directories(lvdgui_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(lvdgui_app PUBLIC lvdgui_wave lvdtools)
lvd_target_warnings(lvdgui_app)

add_executable(lvdsim-gui WIN32 app/gui_main.cpp)
target_link_libraries(lvdsim-gui PRIVATE lvdgui_app)
lvd_target_warnings(lvdsim-gui)

add_executable(lvdsim-wave-demo WIN32 app/main.cpp)
target_link_libraries(lvdsim-wave-demo PRIVATE lvdgui_wave)
lvd_target_warnings(lvdsim-wave-demo)

if(LVDSIM_BUILD_TESTS)
    add_subdirectory(tests)
endif()

if(LVDSIM_BUILD_BENCH)
    add_executable(bench_paint bench/bench_paint.cpp)
    target_link_libraries(bench_paint PRIVATE lvdgui_wave)
    lvd_target_warnings(bench_paint)
    add_executable(bench_transcript bench/bench_transcript.cpp)
    target_link_libraries(bench_transcript PRIVATE lvdgui_app)
    lvd_target_warnings(bench_transcript)
endif()
