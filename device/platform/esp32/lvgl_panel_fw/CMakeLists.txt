# The panel firmware as an ESP-IDF component: the shared core, the board's
# display and touch drivers, MQTT, and the task that runs the UI. ESPHome
# builds it into the firmware (see ../components/lvgl_panel).
set(CORE "${CMAKE_CURRENT_LIST_DIR}/../../../core")
set(CORE_SRCS
  ${CORE}/panel.c
  ${CORE}/ui.c
  ${CORE}/page_climate.c
  ${CORE}/page_music.c
  ${CORE}/page_lights.c
  ${CORE}/page_energy.c
  ${CORE}/page_winder.c
  ${CORE}/page_car.c
  ${CORE}/widgets.c
  ${CORE}/weather.c
  ${CORE}/notify.c
  ${CORE}/info.c
  ${CORE}/weather_icon.c
  ${CORE}/fonts/font_clock_xl.c
  ${CORE}/fonts/font_icons_32.c
  ${CORE}/fonts/font_icons_20.c
  ${CORE}/fonts/font_clock_ring.c
  ${CORE}/idle.c
  ${CORE}/i18n.c
  ${CORE}/demo.c)

# The MQTT client and cJSON: built into ESP-IDF 5. From ESP-IDF 6 they are
# components of their own, which idf_component.yml brings in.
set(BUILT_IN_ONLY_BEFORE_6 "")
if(IDF_VERSION_MAJOR LESS 6)
  set(BUILT_IN_ONLY_BEFORE_6 mqtt json)
endif()

idf_component_register(
  SRCS panel_app.c display.c touch.c net.c lv_mem_psram.c ${CORE_SRCS}
  INCLUDE_DIRS . ${CORE}
  PRIV_REQUIRES esp_lcd esp_driver_spi esp_driver_i2c esp_driver_ledc esp_driver_gpio
                esp_timer esp_event esp_hw_support esp_wifi esp_netif esp_system heap
                ${BUILT_IN_ONLY_BEFORE_6}
  LDFRAGMENTS linker.lf)

# LVGL calls the allocator in lv_mem_psram.c, but nothing in this component
# does, so the linker must be told to keep it.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lv_malloc_core")

# The core is written for desktop compilers too. Warnings in it that are
# specific to this toolchain (integer widths in format strings, for one)
# should not stop an ESP32 build.
set_source_files_properties(${CORE_SRCS} PROPERTIES COMPILE_OPTIONS "-Wno-error=all;-Wno-error=extra;-Wno-format")
