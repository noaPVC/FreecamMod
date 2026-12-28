cmake_minimum_required(VERSION 3.16)
project(Freecam LANGUAGES CXX ASM_MASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

file(GLOB_RECURSE SRC CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.h
)

add_subdirectory(extern)

add_library(${PROJECT_NAME} SHARED
    ${SRC}
    src/hook/daytime_update.asm
 )

target_include_directories(${PROJECT_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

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
if(FREECAM_BUILD_TESTS)
    enable_testing()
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
endif()
