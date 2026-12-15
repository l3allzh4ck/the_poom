# Standalone GAME SLOT image: ESP-NOW link test between two POOMs.
# Build it on its own (not part of the main firmware) and copy the .bin to /sdcard/apps.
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
project(poom_espnow_test)
