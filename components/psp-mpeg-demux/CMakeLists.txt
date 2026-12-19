# SPDX-License-Identifier: GPL-3.0-only
# Copyright (c) 2026 The Nimbus Recompilation Project.
#
add_library(hashi_psp_mpeg_demux STATIC src/psp_mpeg_demux.c)
add_library(hashi::psp_mpeg_demux ALIAS hashi_psp_mpeg_demux)
target_include_directories(hashi_psp_mpeg_demux PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(hashi_psp_mpeg_demux PRIVATE -Wall -Wextra)

if(HASHI_BUILD_TESTS)
  add_executable(test_hashi_psp_mpeg_demux tests/test_psp_mpeg_demux.c)
  target_link_libraries(test_hashi_psp_mpeg_demux PRIVATE hashi::psp_mpeg_demux)
  hashi_configure_test(test_hashi_psp_mpeg_demux)
  add_test(NAME hashi_psp_mpeg_demux COMMAND test_hashi_psp_mpeg_demux)
endif()
