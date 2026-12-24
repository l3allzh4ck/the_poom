# Standalone GAME SLOT image: HOT POTATO, a two-POOM pass-the-potato game.
# Build it on its own (not part of the main firmware) and load it through GAME SLOT.
cmake_minimum_required(VERSION 3.16)

set(POOM_ROOT "${CMAKE_CURRENT_LIST_DIR}/../..")

# Only the display stack, the buzzer and the LED driver from the main repo are reused.
set(EXTRA_COMPONENT_DIRS
    "${POOM_ROOT}/board"
    "${POOM_ROOT}/drivers/i2c"
    "${POOM_ROOT}/drivers/buzzer"
    "${POOM_ROOT}/drivers/ws2812"
    "${POOM_ROOT}/third-party/oled"
    "${POOM_ROOT}/modules/poom_arduboy_display"
)
set(COMPONENTS main)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
set(PROJECT_VER "1.0.0")
project(poom_hot_potato)
