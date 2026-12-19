# SPDX-License-Identifier: GPL-3.0-only
# Copyright (c) 2026 The Nimbus Recompilation Project.
#
add_library(hashi_gba_dev STATIC
  src/gba_bus.c
  src/gba_clock.c
  src/gba_dma.c
  src/gba_eeprom.c
  src/gba_irq.c
  src/gba_lcd.c
  src/gba_memory.c
  src/gba_mmio.c
  src/gba_timers.c
  src/gba_video.c
)
add_library(hashi::gba_dev ALIAS hashi_gba_dev)
target_include_directories(hashi_gba_dev PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(hashi_gba_dev PUBLIC hashi::gba_audio)
target_compile_options(hashi_gba_dev PRIVATE -Wall -Wextra)

if(HASHI_BUILD_TESTS)
  foreach(t
    bus_contract
    clock_contract
    dma_contract
    eeprom_contract
    eeprom_host_contract
    irq_contract
    lcd_contract
    memory_contract
    mmio_contract
    timer_contract
    video_contract
  )
    add_executable(test_hashi_gbadev_${t} tests/${t}.c)
    target_link_libraries(test_hashi_gbadev_${t} PRIVATE hashi::gba_dev)
    hashi_configure_test(test_hashi_gbadev_${t})
    add_test(NAME hashi_gbadev_${t} COMMAND test_hashi_gbadev_${t})
  endforeach()
endif()
