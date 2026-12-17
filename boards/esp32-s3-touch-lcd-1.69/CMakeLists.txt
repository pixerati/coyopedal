cmake_minimum_required(VERSION 3.16)

# Waveshare ESP32-S3-Touch-LCD-1.69, composed from the shared ESP32-S3 sources in @geastack/targets
# (ST7789 panel pipeline, CST816 touch, QMI8658 IMU). This directory is copied to
# node_modules/@geastack/targets/targets/ by scripts/install-board-targets.mjs so the relative
# includes below resolve.
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../esp32/components")
include("${CMAKE_CURRENT_LIST_DIR}/../esp32/app_project.cmake")
set(GEA_EMBEDDED_APP
    "coyopedal"
    CACHE STRING "Example app to build (must match a package.json gea.id)")
set(PROJECT_VER
    "${GEA_EMBEDDED_APP}"
    CACHE STRING "Firmware app id" FORCE)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
gea_solve_dependencies_in_build_dir()
project(gea_embedded)
