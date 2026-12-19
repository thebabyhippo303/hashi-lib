# SPDX-License-Identifier: GPL-3.0-only
# Copyright (c) 2026 The Nimbus Recompilation Project.
#
add_library(hashi_ps2_iso STATIC src/ps2_iso.c)
add_library(hashi::ps2_iso ALIAS hashi_ps2_iso)
target_include_directories(hashi_ps2_iso PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(hashi_ps2_iso PRIVATE -Wall -Wextra)

if(HASHI_BUILD_TESTS)
  add_executable(test_hashi_ps2_iso tests/test_ps2_iso.c)
  target_link_libraries(test_hashi_ps2_iso PRIVATE hashi::ps2_iso)
  hashi_configure_test(test_hashi_ps2_iso)
  add_test(NAME hashi_ps2_iso COMMAND test_hashi_ps2_iso)
endif()
