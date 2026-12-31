cmake_minimum_required(VERSION 3.21)
project(mdaq VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(MDAQ_BUILD_VERSION "${PROJECT_VERSION}" CACHE STRING "Version string embedded into binaries")

set(MDAQ_VERSION_HEADER_IN "${CMAKE_BINARY_DIR}/generated/mdaq_version.hpp.in")
set(MDAQ_VERSION_HEADER    "${CMAKE_BINARY_DIR}/generated/mdaq_version.hpp")
file(WRITE "${MDAQ_VERSION_HEADER_IN}"
    "#pragma once\n#define MDAQ_VERSION_STRING \"@MDAQ_BUILD_VERSION@\"\n"
)
configure_file("${MDAQ_VERSION_HEADER_IN}" "${MDAQ_VERSION_HEADER}" @ONLY)
include_directories("${CMAKE_BINARY_DIR}/generated")

if(MSVC)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
    add_compile_options(/utf-8 /permissive- /Zc:__cplusplus)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

option(MDAQ_BUILD_CLI "Build standalone mdaq CLI without Qt" ON)
option(MDAQ_BUILD_GUI "Build Qt6 QML Dashboard" ON)

add_subdirectory(core)

if(MDAQ_BUILD_CLI)
    add_subdirectory(cli)
endif()

if(MDAQ_BUILD_GUI)
    add_subdirectory(gui)
endif()
