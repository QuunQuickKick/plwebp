# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 QQK
cmake_minimum_required(VERSION 3.20)
project(plwebp LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Match the /MT static CRT used by the libwebp build.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

# Install prefix of the static libwebp build created by build.ps1.
set(WEBP_INSTALL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../build/webp-install"
    CACHE PATH "libwebp install prefix (headers and static libraries)")
get_filename_component(WEBP_INSTALL_DIR "${WEBP_INSTALL_DIR}" ABSOLUTE)

set(WEBP_LIBRARY "${WEBP_INSTALL_DIR}/lib/libwebp.lib" CACHE FILEPATH "libwebp static library")
set(WEBPMUX_LIBRARY "${WEBP_INSTALL_DIR}/lib/libwebpmux.lib" CACHE FILEPATH "libwebpmux static library")
set(SHARPYUV_LIBRARY "${WEBP_INSTALL_DIR}/lib/libsharpyuv.lib" CACHE FILEPATH "libsharpyuv static library")

foreach(_lib IN ITEMS "${WEBP_LIBRARY}" "${WEBPMUX_LIBRARY}" "${SHARPYUV_LIBRARY}")
  if(NOT EXISTS "${_lib}")
    message(FATAL_ERROR "Required static library not found: ${_lib}")
  endif()
endforeach()
if(NOT EXISTS "${WEBP_INSTALL_DIR}/include/webp/encode.h")
  message(FATAL_ERROR "libwebp headers not found under ${WEBP_INSTALL_DIR}")
endif()

# The repository-root VERSION file is the single source of truth for the
# version (shared by CMake, build.ps1, the CI workflow and tools/release.ps1).
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/../VERSION" PLWEBP_VERSION LIMIT_COUNT 1)
if(NOT PLWEBP_VERSION MATCHES [=[^[0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z.-]+)?(\+[0-9A-Za-z.-]+)?$]=])
  message(FATAL_ERROR "Invalid or missing VERSION file: '${PLWEBP_VERSION}'")
endif()

# Canonical BSD-3-Clause common core vendored at a fixed commit. The snapshot
# and pin file are verified by build.ps1 before configuring.
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../common/pltools-common" "${CMAKE_CURRENT_BINARY_DIR}/pltools-common")

add_executable(plwebp WIN32
  src/main.cc
  src/exif.cc
  src/win_decode.cc
  src/encode.cc
)

target_compile_definitions(plwebp PRIVATE
  UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
  PLWEBP_VERSION="${PLWEBP_VERSION}"
)

target_compile_options(plwebp PRIVATE /W4 /utf-8 /permissive-)

target_include_directories(plwebp PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${WEBP_INSTALL_DIR}/include"
)

target_link_libraries(plwebp PRIVATE
  plcommon
  "${WEBP_LIBRARY}"
  "${WEBPMUX_LIBRARY}"
  "${SHARPYUV_LIBRARY}"
)

# Also copy the exe next to the build output for convenience.
add_custom_command(TARGET plwebp POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "$<TARGET_FILE:plwebp>" "${CMAKE_CURRENT_BINARY_DIR}/plwebp.exe")
