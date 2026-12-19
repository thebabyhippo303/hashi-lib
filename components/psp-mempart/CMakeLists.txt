# SPDX-License-Identifier: GPL-3.0-only
# Copyright (c) 2026 The Nimbus Recompilation Project.
#
add_library(hashi_psp_mempart STATIC src/psp_mempart.c)
add_library(hashi::psp_mempart ALIAS hashi_psp_mempart)
target_include_directories(hashi_psp_mempart PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(hashi_psp_mempart PRIVATE -Wall -Wextra)

if(HASHI_BUILD_TESTS)
  add_executable(test_hashi_psp_mempart tests/test_psp_mempart.c)
  target_link_libraries(test_hashi_psp_mempart PRIVATE hashi::psp_mempart)
  hashi_configure_test(test_hashi_psp_mempart)
  add_test(NAME hashi_psp_mempart COMMAND test_hashi_psp_mempart)
endif()
