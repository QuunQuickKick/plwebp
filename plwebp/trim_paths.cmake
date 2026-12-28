# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 QQK
#
# Injected via CMAKE_PROJECT_INCLUDE into every CMake project of the build
# (libwebp, plwebp) so that MSVC does not embed the builder's absolute source
# paths in __FILE__ strings inside the binaries.
#
# PLWEBP_TRIM_ROOT is passed by build.ps1 at configure time and is never
# hard-coded in the repository.
if(WIN32 AND DEFINED PLWEBP_TRIM_ROOT AND NOT PLWEBP_TRIM_ROOT STREQUAL "")
  file(TO_NATIVE_PATH "${PLWEBP_TRIM_ROOT}" _plwebp_trim_root)
  string(REGEX REPLACE "[/\\\\]+$" "" _plwebp_trim_root "${_plwebp_trim_root}")
  foreach(_plwebp_lang IN ITEMS C CXX)
    if(NOT CMAKE_${_plwebp_lang}_FLAGS MATCHES "d1trimfile")
      set(CMAKE_${_plwebp_lang}_FLAGS
          "${CMAKE_${_plwebp_lang}_FLAGS} \"/d1trimfile:${_plwebp_trim_root}\"")
    endif()
  endforeach()
  add_compile_options(
    "$<$<COMPILE_LANGUAGE:C,CXX>:/d1trimfile:${_plwebp_trim_root}>")
endif()
