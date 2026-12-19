# SPDX-License-Identifier: GPL-3.0-only
# Copyright (c) 2026 The Nimbus Recompilation Project.
#
add_library(hashi_psp_cso STATIC src/psp_cso.c)
add_library(hashi::psp_cso ALIAS hashi_psp_cso)
target_include_directories(hashi_psp_cso PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(hashi_psp_cso PRIVATE -Wall -Wextra)

if(HASHI_BUILD_TESTS)
  add_executable(test_hashi_psp_cso tests/test_psp_cso.c)
  target_link_libraries(test_hashi_psp_cso PRIVATE hashi::psp_cso)
  hashi_configure_test(test_hashi_psp_cso)
  add_test(NAME hashi_psp_cso COMMAND test_hashi_psp_cso)
endif()
