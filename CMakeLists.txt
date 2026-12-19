# SPDX-License-Identifier: GPL-3.0-only
# Copyright (c) 2026 The Nimbus Recompilation Project.
#
cmake_minimum_required(VERSION 3.16)
project(hashi VERSION 0.1.0 LANGUAGES C CXX)

option(HASHI_BUILD_TESTS "Build Hashi component unit tests" ON)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(HASHI_BUILD_TESTS)
  enable_testing()
endif()

function(hashi_configure_test target)
  target_compile_options(${target} PRIVATE -UNDEBUG -Wall -Wextra)
endfunction()

add_subdirectory(components/psp-sas)
add_subdirectory(components/psp-cso)
add_subdirectory(components/psp-io)
add_subdirectory(components/psp-mpeg-demux)
add_subdirectory(components/psp-mempart)
add_subdirectory(components/ps2-iso)
add_subdirectory(components/gc-dev)
add_subdirectory(components/gc-cheats)
add_subdirectory(components/gba-bios)
add_subdirectory(components/gba-audio)
add_subdirectory(components/gba-dev)

add_library(hashi INTERFACE)
add_library(hashi::hashi ALIAS hashi)
target_link_libraries(hashi INTERFACE
  hashi::psp_sas
  hashi::psp_cso
  hashi::psp_io
  hashi::psp_mpeg_demux
  hashi::psp_mempart
  hashi::ps2_iso
  hashi::gc_dev
  hashi::gc_cheats
  hashi::gba_bios
  hashi::gba_audio
  hashi::gba_dev
)
