cmake_minimum_required(VERSION 3.20)
project(xrm_spatial_cinema VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Shared C++20 core library (compiles cleanly for macOS/visionOS/iOS, Android NDK, Linux, Windows)
add_library(xrmcore STATIC
    core/src/xrm_zip.cpp
    core/src/xrm_json.cpp
    core/src/xrm_lighting.cpp
    core/src/xrm_audio_fp.cpp
    core/src/xrm_room.cpp
    core/src/xrm_engine.cpp
)

target_include_directories(xrmcore
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/core/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/core/src
)

if (MSVC)
    target_compile_options(xrmcore PRIVATE /W4)
else()
    target_compile_options(xrmcore PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Native audio-fingerprint indexer CLI (used by tools/xrm_pack.py so indexer & matcher share 100% identical DSP)
add_executable(xrm-afp-index
    tools/xrm_afp_index.cpp
)
target_link_libraries(xrm-afp-index PRIVATE xrmcore)

# End-to-end & unit test suite
enable_testing()
add_executable(test_xrmcore
    tests/test_xrmcore.cpp
)
target_link_libraries(test_xrmcore PRIVATE xrmcore)
add_test(NAME xrmcore_tests COMMAND test_xrmcore)
