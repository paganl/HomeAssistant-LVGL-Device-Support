# The ESP32 platform layer plus the shared core, as one component.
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
  ${CORE}/weather_icon.c
  ${CORE}/fonts/font_clock_xl.c
  ${CORE}/fonts/font_icons_32.c
  ${CORE}/fonts/font_icons_20.c
  ${CORE}/fonts/font_clock_ring.c
  ${CORE}/idle.c
  ${CORE}/i18n.c
  ${CORE}/demo.c)

idf_component_register(
  SRCS main.c display.c touch.c net.c ${CORE_SRCS}
  INCLUDE_DIRS . ${CORE}
  LDFRAGMENTS linker.lf)

# The core is written for desktop compilers too. Warnings in it that are
# specific to this toolchain (integer widths in format strings, for one)
# should not stop an ESP32 build.
set_source_files_properties(${CORE_SRCS} PROPERTIES COMPILE_OPTIONS "-Wno-error=all;-Wno-error=extra;-Wno-format")
