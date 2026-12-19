# SPDX-License-Identifier: GPL-3.0-only
# Copyright (c) 2026 The Nimbus Recompilation Project.
#
add_library(hashi_psp_io STATIC
  src/psp_io_disc.c
  src/psp_io_cso.c
  src/psp_io_msfs.c
  src/psp_io_core.c
)
add_library(hashi::psp_io ALIAS hashi_psp_io)
target_include_directories(hashi_psp_io PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(hashi_psp_io PRIVATE hashi::psp_cso)
target_compile_options(hashi_psp_io PRIVATE -Wall -Wextra)

if(HASHI_BUILD_TESTS)
  add_executable(test_hashi_psp_io tests/test_psp_io.c)
  target_link_libraries(test_hashi_psp_io PRIVATE hashi::psp_io)
  hashi_configure_test(test_hashi_psp_io)
  add_test(NAME hashi_psp_io COMMAND test_hashi_psp_io)
endif()
