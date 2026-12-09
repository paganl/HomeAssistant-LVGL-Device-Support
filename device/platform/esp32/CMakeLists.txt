# ESP-IDF project for ESP32 panels. Build with:  idf.py build
cmake_minimum_required(VERSION 3.16)

# Wi-Fi and broker settings live in sdkconfig.secrets, which is not committed.
set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.secrets")
  list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.secrets")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(lvgl_panel_esp32)
