# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.22)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(zx_combine)

# Путь к конфигурации LVGL — ГЛОБАЛЬНО для ВСЕХ компонентов (включая сам
# компонент lvgl; иначе liblvgl соберётся с дефолтным lv_conf и наши настройки
# — в т.ч. LV_USE_STDLIB_MALLOC=LV_STDLIB_CUSTOM — не применятся).
idf_build_set_property(COMPILE_OPTIONS "-DLV_CONF_PATH=\"${CMAKE_SOURCE_DIR}/main/lv_conf.h\"" APPEND)
