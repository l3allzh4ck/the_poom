# Standalone GAME SLOT image: TETHER, the rope-swing climbing game.
# Build it on its own (not part of the main firmware) and write it to the game slot.
cmake_minimum_required(VERSION 3.16)

set(POOM_ROOT "${CMAKE_CURRENT_LIST_DIR}/../..")

# Only the small display stack and the buzzer driver from the main repo are reused.
set(EXTRA_COMPONENT_DIRS
    "${POOM_ROOT}/board"
    "${POOM_ROOT}/drivers/i2c"
    "${POOM_ROOT}/drivers/buzzer"
    "${POOM_ROOT}/third-party/oled"
    "${POOM_ROOT}/modules/poom_arduboy_display"
)
set(COMPONENTS main)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(poom_tether)
