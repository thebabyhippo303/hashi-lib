# SPDX-License-Identifier: GPL-3.0-only
# Copyright (c) 2026 The Nimbus Recompilation Project.
#
add_library(hashi_gba_bios STATIC
  src/gba_bios.c
  src/gba_bios_timing.c
)
add_library(hashi::gba_bios ALIAS hashi_gba_bios)
target_include_directories(hashi_gba_bios PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(hashi_gba_bios PRIVATE -Wall -Wextra)

if(HASHI_BUILD_TESTS)
  foreach(t bios_contract bios_timing_contract)
    add_executable(test_hashi_gba_${t} tests/${t}.c)
    target_link_libraries(test_hashi_gba_${t} PRIVATE hashi::gba_bios)
    hashi_configure_test(test_hashi_gba_${t})
    add_test(NAME hashi_gba_${t} COMMAND test_hashi_gba_${t})
  endforeach()
endif()
