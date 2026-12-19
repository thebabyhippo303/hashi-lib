# SPDX-License-Identifier: GPL-3.0-only
# Copyright (c) 2026 The Nimbus Recompilation Project.
#
add_library(hashi_psp_sas STATIC src/psp_sas.c)
add_library(hashi::psp_sas ALIAS hashi_psp_sas)
target_include_directories(hashi_psp_sas PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(hashi_psp_sas PRIVATE -Wall -Wextra)

if(HASHI_BUILD_TESTS)
  add_executable(test_hashi_psp_sas tests/test_psp_sas.c)
  target_link_libraries(test_hashi_psp_sas PRIVATE hashi::psp_sas)
  hashi_configure_test(test_hashi_psp_sas)
  add_test(NAME hashi_psp_sas COMMAND test_hashi_psp_sas)
endif()
