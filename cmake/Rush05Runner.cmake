# SPDX-License-Identifier: GPL-3.0-or-later

target_sources(nds_runner PRIVATE
    src/sonic_launcher.cpp
    src/sonic_pc_settings.cpp
    src/sonic_player_trace.cpp
    src/sonic_player_mania_runtime.cpp
    src/sonic_diag_log.cpp)
# The generic runner tests also compile runtime_arm.cpp, but do not link
# the title-specific player bridge.
set_property(SOURCE src/runtime_arm.cpp APPEND PROPERTY COMPILE_DEFINITIONS
    "$<$<STREQUAL:$<TARGET_PROPERTY:NAME>,nds_runner>:SONIC_MANIA_STATE_BRIDGE=1>")
target_link_libraries(nds_runner PRIVATE comdlg32 shell32)
set_target_properties(nds_runner PROPERTIES OUTPUT_NAME SonicRush WIN32_EXECUTABLE TRUE)
if(WIN32)
    enable_language(RC)
    target_sources(nds_runner PRIVATE src/sonic_rush.rc)
    set_source_files_properties(src/sonic_rush.rc PROPERTIES
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/sonic_rush.ico")
endif()

# Game-free PC Settings tests: defaults/legacy/invalid config fallbacks, save
# round trips, and the real PC menu registration for the Physics option.
add_executable(sonic_pc_settings_test
    tests/sonic_pc_settings_test.cpp
    src/sonic_pc_settings.cpp)
target_include_directories(sonic_pc_settings_test PRIVATE
    src
    tests
    "${CMAKE_CURRENT_SOURCE_DIR}/../recompiler/armv4t"
    "${NDS_RECOMP_UI_ROOT}/src"
    "${NDS_RECOMP_UI_ROOT}/src/common")
ndsrecomp_link_tomlpp(sonic_pc_settings_test)
if(TARGET SDL3::SDL3)
    target_link_libraries(sonic_pc_settings_test PRIVATE SDL3::SDL3)
    add_custom_command(TARGET sonic_pc_settings_test POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:SDL3::SDL3>"
                "$<TARGET_FILE_DIR:sonic_pc_settings_test>")
endif()
add_test(NAME sonic_pc_settings_test COMMAND sonic_pc_settings_test)

# Game-free tests for the pure player trace gate/input-schedule helpers.
add_executable(sonic_player_trace_model_test
    tests/sonic_player_trace_model_test.cpp)
target_include_directories(sonic_player_trace_model_test PRIVATE src)
add_test(NAME sonic_player_trace_model_test COMMAND sonic_player_trace_model_test)

# Game-free tests for Mania-style movement math, character parity, special
# handoffs and tick-based determinism.
add_executable(sonic_player_mania_test
    tests/sonic_player_mania_test.cpp)
target_include_directories(sonic_player_mania_test PRIVATE src)
add_test(NAME sonic_player_mania_test COMMAND sonic_player_mania_test)

# Game-free integration tests for the real runtime callbacks with fake RAM,
# bus, tick and physics-style dependencies (Original zero-write, skip paths,
# intro latch/work-change cleanup, presentation-repeat idempotence).
add_executable(sonic_player_mania_runtime_test
    tests/sonic_player_mania_runtime_test.cpp
    src/sonic_player_mania_runtime.cpp)
target_include_directories(sonic_player_mania_runtime_test PRIVATE src)
target_compile_definitions(sonic_player_mania_runtime_test
    PRIVATE SONIC_MANIA_TEST_BRIDGE=1)
add_test(NAME sonic_player_mania_runtime_test
         COMMAND sonic_player_mania_runtime_test)

# Independently exercise charge, decay, signed release, gates and handoffs.
add_executable(sonic_player_mania_spindash_test tests/sonic_player_mania_spindash_test.cpp)
target_include_directories(sonic_player_mania_spindash_test PRIVATE src)
add_test(NAME sonic_player_mania_spindash_test COMMAND sonic_player_mania_spindash_test)

add_executable(sonic_player_mania_spindash_runtime_test
    tests/sonic_player_mania_spindash_runtime_test.cpp src/sonic_player_mania_runtime.cpp)
target_include_directories(sonic_player_mania_spindash_runtime_test PRIVATE src)
target_compile_definitions(sonic_player_mania_spindash_runtime_test PRIVATE SONIC_MANIA_TEST_BRIDGE=1)
add_test(NAME sonic_player_mania_spindash_runtime_test COMMAND sonic_player_mania_spindash_runtime_test)

# Charged Drop Dash presentation: ordinary, cancelled and non-player draws
# must pass through; both player characters share the same phase/silhouette.
add_executable(sonic_player_mania_drop_visual_test tests/sonic_player_mania_drop_visual_test.cpp)
target_include_directories(sonic_player_mania_drop_visual_test PRIVATE src)
add_test(NAME sonic_player_mania_drop_visual_test COMMAND sonic_player_mania_drop_visual_test)
