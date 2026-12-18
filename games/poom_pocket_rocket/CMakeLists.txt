# Standalone GAME SLOT image: Pocket Rocket by jaychugstein (MIT), ported to the POOM.
# Build it on its own (not part of the main firmware) and load it with GAME SLOT > LOAD NEW BIN.
cmake_minimum_required(VERSION 3.16)

set(POOM_ROOT "${CMAKE_CURRENT_LIST_DIR}/../..")

# Only the small display stack from the main repo is reused.
set(EXTRA_COMPONENT_DIRS
    "${POOM_ROOT}/board"
    "${POOM_ROOT}/drivers/i2c"
    "${POOM_ROOT}/third-party/oled"
    "${POOM_ROOT}/modules/poom_arduboy_display"
)
set(COMPONENTS main)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(poom_pocket_rocket)
