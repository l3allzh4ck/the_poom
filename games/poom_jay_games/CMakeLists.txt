# Standalone GAME SLOT images: jaychugstein's Arduboy games (MIT), ported to the POOM.
# Build one game with:   idf.py -DJAY_GAME=<folder in main/jay> build
# Build them all with:   .\build_all.ps1   (one .bin per game in out\)
# Load a .bin with GAME SLOT > LOAD NEW BIN.
cmake_minimum_required(VERSION 3.16)

set(POOM_ROOT "${CMAKE_CURRENT_LIST_DIR}/../..")

if(NOT DEFINED JAY_GAME)
    set(JAY_GAME "BalloonBabe")
endif()
set(JAY_GAME "${JAY_GAME}" CACHE STRING "Which of Jay's games to build (folder in main/jay)" FORCE)

# Only the small screen stack from the main repo is reused.
set(EXTRA_COMPONENT_DIRS
    "${POOM_ROOT}/board"
    "${POOM_ROOT}/drivers/i2c"
    "${POOM_ROOT}/third-party/oled"
)
set(COMPONENTS main)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(poom_jay_games)
