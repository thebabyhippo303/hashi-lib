# SPDX-License-Identifier: GPL-3.0-only
# Copyright (c) 2026 The Nimbus Recompilation Project.
#
add_library(hashi_gba_audio STATIC
  src/gba_audio.cpp
  src/gba_psg.cpp
)
add_library(hashi::gba_audio ALIAS hashi_gba_audio)
target_include_directories(hashi_gba_audio PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(hashi_gba_audio PRIVATE -Wall -Wextra)

if(HASHI_BUILD_TESTS)
  foreach(t gba_check gba_psg_check gba_determinism)
    add_executable(test_hashi_${t} tests/${t}.cpp)
    target_link_libraries(test_hashi_${t} PRIVATE hashi::gba_audio)
    target_include_directories(test_hashi_${t} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    hashi_configure_test(test_hashi_${t})
    add_test(NAME hashi_${t} COMMAND test_hashi_${t})
  endforeach()
endif()
