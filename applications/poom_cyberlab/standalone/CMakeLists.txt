cmake_minimum_required(VERSION 3.16)
get_filename_component(POOM "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(EXTRA_COMPONENT_DIRS
    "${POOM}/board"
    "${POOM}/drivers/button_driver"
    "${POOM}/drivers/i2c"
    "${POOM}/drivers/ws2812"
    "${POOM}/third-party/oled"
    "${POOM}/modules/poom_sbus"
    "${POOM}/modules/poom_arduboy_display"
    "${POOM}/applications/poom_cyberlab")
set(COMPONENTS main)
# Resolve the existing POOM partition file from this separate project.
file(READ "${POOM}/sdkconfig.defaults" defaults)
string(REPLACE "\"partitions.csv\"" "\"${POOM}/partitions.csv\"" defaults "${defaults}")
file(WRITE "${CMAKE_BINARY_DIR}/poom.defaults" "${defaults}")
set(SDKCONFIG_DEFAULTS "${CMAKE_BINARY_DIR}/poom.defaults;${POOM}/sdkconfig.esp32c5.ram_optimization")
set(SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig")
# CyberLab version: also the .bin name (cyberlab-v<version>.bin).
set(PROJECT_VER "0.7.5")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(cyberlab)
