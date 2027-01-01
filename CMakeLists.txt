cmake_minimum_required(VERSION 3.16)
project(Freecam LANGUAGES CXX ASM_MASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
option(FREECAM_DYNAMIC "Offline tagged scenery experiment" OFF)
option(FREECAM_GRID "Experimental offline field stream center (requires coverage)" OFF)
if(FREECAM_GRID AND NOT FREECAM_DYNAMIC)
    message(FATAL_ERROR "FREECAM_GRID requires FREECAM_DYNAMIC")
endif()
option(FREECAM_IGCS "Optional IGCS Connector camera feed and screenshot callbacks" OFF)

file(GLOB_RECURSE SRC CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.h
)

add_subdirectory(extern)
if(NOT FREECAM_IGCS)
    list(FILTER SRC EXCLUDE REGEX "/gui/connector/")
endif()

add_library(${PROJECT_NAME} SHARED
    ${SRC}
    src/hook/daytime_update.asm
 )

target_include_directories(${PROJECT_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
if(FREECAM_DYNAMIC)
    target_compile_definitions(${PROJECT_NAME} PRIVATE FREECAM_DYNAMIC)
endif()
if(FREECAM_IGCS)
    target_compile_definitions(${PROJECT_NAME} PRIVATE FREECAM_IGCS)
endif()

target_link_libraries(${PROJECT_NAME} PRIVATE
    extern::all
    d3d12
    dxgi
    d3dcompiler
    Shell32
    Version
)

set(DLL_OUTPUT_DIR "" CACHE PATH "Directory to copy the built DLL to (e.g. mods folder)")
if(DLL_OUTPUT_DIR)
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:${PROJECT_NAME}>
        "${DLL_OUTPUT_DIR}"
    )
endif()

add_custom_target(GenerateBuildInfoHeader ALL
    COMMAND ${CMAKE_COMMAND}
        -DSRC_DIR=${CMAKE_SOURCE_DIR}
        -DDST_DIR=${CMAKE_BINARY_DIR}/generated
        -P ${CMAKE_SOURCE_DIR}/cmake/generate_build_info.cmake
    BYPRODUCTS ${CMAKE_BINARY_DIR}/generated/build_info.h
    COMMENT "Generating build_info.h"
)

add_dependencies(${PROJECT_NAME} GenerateBuildInfoHeader)
target_include_directories(${PROJECT_NAME} PRIVATE ${CMAKE_BINARY_DIR}/generated)

option(FREECAM_BUILD_TESTS "Build offline camera playback tests" OFF)
if(FREECAM_GRID)
    target_compile_definitions(Freecam PRIVATE FREECAM_GRID)
endif()
if(FREECAM_BUILD_TESTS)
    enable_testing()
    add_executable(FreecamShotTests tests/shot_visibility.cpp src/utils/debug.cpp)
    target_include_directories(FreecamShotTests PRIVATE src)
    target_link_libraries(FreecamShotTests PRIVATE extern::all)
    add_test(NAME shot-visibility COMMAND FreecamShotTests)
    if(FREECAM_DYNAMIC)
        add_executable(FreecamDynamicTests tests/dynamic.cpp src/hook/scenery_draw.cpp
            src/core/features/flight_observation.cpp src/utils/debug.cpp src/utils/types.cpp)
        target_compile_definitions(FreecamDynamicTests PRIVATE FREECAM_DYNAMIC)
        target_include_directories(FreecamDynamicTests PRIVATE src)
        target_link_libraries(FreecamDynamicTests PRIVATE extern::all d3d12 dxgi d3dcompiler Version)
        add_test(NAME dynamic-camera COMMAND FreecamDynamicTests camera)
        add_test(NAME dynamic-render COMMAND FreecamDynamicTests render)
        set_tests_properties(dynamic-camera dynamic-render PROPERTIES TIMEOUT 45)
    endif()
    # Real hidden-window D3D12/ImGui menu, with no DLL entry point or installed hooks.
    set(OVERLAY_SOURCES ${SRC})
    list(FILTER OVERLAY_SOURCES EXCLUDE REGEX "/(dllmain|freecam)\\.cpp$")
    add_executable(FreecamOverlayTests tests/overlay_startup.cpp ${OVERLAY_SOURCES} src/hook/daytime_update.asm)
    if(FREECAM_GRID)
        target_compile_definitions(FreecamOverlayTests PRIVATE FREECAM_GRID)
        add_executable(FreecamGridTests tests/grid_test.cpp)
        target_include_directories(FreecamGridTests PRIVATE src)
        add_test(NAME grid-policy COMMAND FreecamGridTests)
        add_executable(FreecamFogFixture tests/fog_fixture.cpp src/core/features/flight_observation.cpp
            src/utils/debug.cpp src/utils/types.cpp)
        target_compile_definitions(FreecamFogFixture PRIVATE FREECAM_GRID FREECAM_DYNAMIC)
        target_include_directories(FreecamFogFixture PRIVATE src)
        target_link_libraries(FreecamFogFixture PRIVATE extern::all Version)
        add_test(NAME fog-control COMMAND FreecamFogFixture)
        add_executable(FreecamGridFixture tests/grid_fixture.cpp src/hook/fog_control.cpp src/core/features/flight_observation.cpp
            src/utils/debug.cpp src/utils/types.cpp)
        target_compile_definitions(FreecamGridFixture PRIVATE FREECAM_GRID FREECAM_DYNAMIC)
        target_include_directories(FreecamGridFixture PRIVATE src)
        target_link_libraries(FreecamGridFixture PRIVATE extern::all Version)
        add_test(NAME grid-integration COMMAND FreecamGridFixture)
    endif()
    add_dependencies(FreecamOverlayTests GenerateBuildInfoHeader)
    if(FREECAM_DYNAMIC)
        target_compile_definitions(FreecamOverlayTests PRIVATE FREECAM_DYNAMIC)
    endif()
    target_include_directories(FreecamOverlayTests PRIVATE src ${CMAKE_BINARY_DIR}/generated)
    target_link_libraries(FreecamOverlayTests PRIVATE extern::all d3d12 dxgi d3dcompiler Shell32 Version)
    if(FREECAM_IGCS)
        target_compile_definitions(FreecamOverlayTests PRIVATE FREECAM_IGCS)
    endif()
    set_target_properties(FreecamOverlayTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/overlay-fixture")
    add_test(NAME overlay-startup COMMAND FreecamOverlayTests "${CMAKE_SOURCE_DIR}/config/config.ini")
    set_tests_properties(overlay-startup PROPERTIES TIMEOUT 45)
    add_executable(FreecamCaptureTests tests/capture_test.cpp src/utils/debug.cpp)
    target_include_directories(FreecamCaptureTests PRIVATE src)
    target_link_libraries(FreecamCaptureTests PRIVATE imgui)
    add_test(NAME capture-size COMMAND FreecamCaptureTests)
    add_executable(FreecamMotionTests tests/motion_test.cpp src/utils/types.cpp)
    target_include_directories(FreecamMotionTests PRIVATE src)
    add_test(NAME shot-motion COMMAND FreecamMotionTests)
    set(SEQUENCE_SOURCES
        src/core/timeline/timeline.cpp
        src/core/timeline/motion.cpp
        src/core/timeline/sequence.cpp
    )
    add_executable(FreecamPlaybackTests
        tests/playback.cpp
        src/core/features/path_recorder.cpp
        src/core/features/flight_observation.cpp
        ${SEQUENCE_SOURCES}
        src/utils/debug.cpp
        src/utils/types.cpp
    )
    target_include_directories(FreecamPlaybackTests PRIVATE src)
    target_link_libraries(FreecamPlaybackTests PRIVATE imgui Version)

    foreach(case IN ITEMS recorder-empty recorder-single recorder-still recorder-hold recorder-tail recorder-mixed
                          timeline-midpoint timeline-end timeline-overshoot timeline-limit)
        add_test(NAME ${case} COMMAND FreecamPlaybackTests ${case})
    endforeach()

    add_executable(FreecamFlightTests
        tests/flight.cpp
        tests/sequencer.cpp
        tests/director.cpp
        tests/scene.cpp
        src/core/timeline/sequence_library.cpp
        src/core/config/config.cpp
        src/core/input/input.cpp
        src/core/free_camera.cpp
        src/core/settings_backup.cpp
        src/core/features/game_state_manager.cpp
        src/core/features/camera_state_manager.cpp
        src/core/features/flight_trace.cpp
        src/core/features/flight_observation.cpp
        src/core/features/frame_stepper.cpp
        src/core/features/path_recorder.cpp
        ${SEQUENCE_SOURCES}
        src/utils/debug.cpp
        src/utils/types.cpp
    )
    add_dependencies(FreecamFlightTests GenerateBuildInfoHeader)
    target_include_directories(FreecamFlightTests PRIVATE src ${CMAKE_BINARY_DIR}/generated)
    target_link_libraries(FreecamFlightTests PRIVATE imgui mINI ModUtils Version d3d12 dxgi)
    if(FREECAM_IGCS)
        target_compile_definitions(FreecamFlightTests PRIVATE FREECAM_IGCS)
        add_test(NAME connector-camera COMMAND FreecamFlightTests director-connector "${CMAKE_SOURCE_DIR}/config/config.ini")
        # Isolate the offline add-on double from both the library and the release package.
        add_library(ConnectorDouble SHARED tests/mock_connector.cpp)
        set_target_properties(ConnectorDouble PROPERTIES OUTPUT_NAME "IgcsConnector" SUFFIX ".addon64"
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/connector-fixture"
            ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/connector-fixture")
        add_executable(FreecamConnectorTests tests/connector_test.cpp src/gui/connector/connector_exports.cpp
            src/utils/debug.cpp src/utils/types.cpp)
        target_compile_definitions(FreecamConnectorTests PRIVATE FREECAM_IGCS)
        target_include_directories(FreecamConnectorTests PRIVATE src)
        target_link_libraries(FreecamConnectorTests PRIVATE imgui)
        add_dependencies(FreecamConnectorTests ConnectorDouble)
        add_test(NAME connector-api COMMAND FreecamConnectorTests "$<TARGET_FILE:ConnectorDouble>")
    endif()
    # Config resolves its INI relative to the executable. Keep fixtures away from the DLL.
    set_target_properties(FreecamFlightTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/fixtures")
    foreach(case IN ITEMS movement-lock mixed-rotation locked-playback flight-trace trace-export keybindings log-stress
                          roll-reset roll-replay roll-inertia command-order freeze-targets freeze-config freeze-popup
                          visibility-reads visibility-grid scenery-preview visibility-marks visibility-command visibility-capacity visibility-panel
                          scene-world scene-lighting scene-effects scene-present scene-center scene-warp
                          options-cycle options-recovery options-invalid options-failure
                          options-contention options-cancel options-budget options-cleanup options-restarts
                          sequence-format sequence-validation sequence-files sequence-protection sequence-motion sequence-transport
                          sequence-camera sequence-edit sequence-capacity sequence-panel
                          director-shake director-relative director-damping director-pad director-ui director-orientation)
        add_test(NAME ${case} COMMAND FreecamFlightTests ${case} "${CMAKE_SOURCE_DIR}/config/config.ini")
    endforeach()
    set_tests_properties(keybindings director-pad PROPERTIES RESOURCE_LOCK config_fixture)
endif()
