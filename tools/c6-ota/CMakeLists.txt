# One-shot tool: upgrades the Tab5's ESP32-C6 to ESP-Hosted 2.12.12 over SDIO.
# Shares the main firmware's chip, PSRAM and SDIO settings and partition table.
cmake_minimum_required(VERSION 3.16)
set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/../../firmware/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
if(NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/fw/c6_app.bin")
    message(FATAL_ERROR "fw/c6_app.bin missing: run tools/c6-ota/fetch_fw.sh first")
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(c6_ota)
