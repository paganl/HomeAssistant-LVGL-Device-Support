cmake_minimum_required(VERSION 3.16)
project(lvgl_panel C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(PANEL_BUILD_SIM "Build the desktop simulator (needs SDL2 and libmosquitto)" ON)
option(PANEL_BUILD_HEADLESS "Build the headless renderer (no extra dependencies)" ON)

include(FetchContent)

# LVGL, configured by device/lv_conf.h
set(LV_CONF_PATH "${CMAKE_CURRENT_SOURCE_DIR}/lv_conf.h" CACHE STRING "" FORCE)
set(LV_BUILD_CONF_PATH "${CMAKE_CURRENT_SOURCE_DIR}/lv_conf.h" CACHE STRING "" FORCE)
set(LV_CONF_BUILD_DISABLE_EXAMPLES ON CACHE BOOL "" FORCE)
set(LV_CONF_BUILD_DISABLE_DEMOS ON CACHE BOOL "" FORCE)
set(LV_CONF_BUILD_DISABLE_THORVG_INTERNAL ON CACHE BOOL "" FORCE)
set(LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(lvgl
  GIT_REPOSITORY https://github.com/lvgl/lvgl.git
  GIT_TAG v9.6.0
  GIT_SHALLOW TRUE)

set(ENABLE_CJSON_TEST OFF CACHE BOOL "" FORCE)
set(ENABLE_CJSON_UNINSTALL OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_AND_STATIC_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
FetchContent_Declare(cjson
  GIT_REPOSITORY https://github.com/DaveGamble/cJSON.git
  GIT_TAG v1.7.18
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(lvgl cjson)

# Shared core: everything that is the same on every platform.
add_library(panel_core STATIC
  core/panel.c
  core/ui.c
  core/page_climate.c
  core/page_music.c
  core/page_lights.c
  core/page_energy.c
  core/page_winder.c
  core/page_car.c
  core/widgets.c
  core/weather.c
  core/notify.c
  core/info.c
  core/weather_icon.c
  core/fonts/font_clock_xl.c
  core/fonts/font_icons_32.c
  core/fonts/font_icons_20.c
  core/fonts/font_clock_ring.c
  core/idle.c
  core/i18n.c
  core/demo.c)
target_include_directories(panel_core PUBLIC core ${cjson_SOURCE_DIR})
target_link_libraries(panel_core PUBLIC lvgl cjson)
if(NOT MSVC)
  target_compile_options(panel_core PRIVATE -Wall -Wextra)
endif()

if(PANEL_BUILD_HEADLESS)
  add_executable(panel_headless platform/headless/main.c)
  target_link_libraries(panel_headless PRIVATE panel_core m)
endif()

if(PANEL_BUILD_SIM)
  find_package(SDL2 REQUIRED)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(MOSQUITTO REQUIRED IMPORTED_TARGET libmosquitto)
  target_compile_definitions(lvgl PUBLIC PANEL_USE_SDL=1)
  if(TARGET SDL2::SDL2)
    target_link_libraries(lvgl PUBLIC SDL2::SDL2)
  elseif(TARGET SDL2::SDL2-static)
    target_link_libraries(lvgl PUBLIC SDL2::SDL2-static)
  else()
    target_include_directories(lvgl PUBLIC ${SDL2_INCLUDE_DIRS})
    target_link_libraries(lvgl PUBLIC ${SDL2_LIBRARIES})
  endif()
  add_executable(panel_sim platform/sim/main.c platform/sim/touch.c platform/sim/art.c
    platform/sim/update.c platform/sim/netinfo.c)
  target_link_libraries(panel_sim PRIVATE panel_core PkgConfig::MOSQUITTO m)

  # Album art needs libcurl to fetch covers. Without it the panel still
  # builds, and the music page keeps its drawn disc.
  find_package(CURL)
  if(CURL_FOUND)
    find_package(Threads REQUIRED)
    # stb_image: a one-file JPEG and PNG decoder, public domain.
    FetchContent_Declare(stb
      GIT_REPOSITORY https://github.com/nothings/stb.git
      GIT_TAG 6b5799bae8a1fe3792691ef4b72ae26434c3e799)
    FetchContent_MakeAvailable(stb)
    target_compile_definitions(panel_sim PRIVATE PANEL_HAVE_ART)
    target_include_directories(panel_sim SYSTEM PRIVATE ${stb_SOURCE_DIR})
    target_link_libraries(panel_sim PRIVATE CURL::libcurl Threads::Threads)
    message(STATUS "Album art: enabled")
  else()
    message(STATUS "Album art: disabled (libcurl not found)")
  endif()
endif()
