/**
 * @file lv_conf.h
 * Configuration for ZX Combine (LVGL v9.6)
 */

#if 1
#ifndef LV_CONF_H
#define LV_CONF_H

#include <stdint.h>

/*============================================================================
 * ЦВЕТА
 *============================================================================*/
#define LV_COLOR_FORMAT_DEFAULT LV_COLOR_FORMAT_RGB565

/*============================================================================
 * ПАМЯТЬ И СТАНДАРТНАЯ БИБЛИОТЕКА
 *============================================================================*/
/* LVGL-память — стандартный malloc (newlib). CONFIG_SPIRAM_USE_MALLOC=y:
 * крупные блоки идут в PSRAM (см. CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL). */
#define LV_USE_STDLIB_MALLOC   LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING   LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF  LV_STDLIB_CLIB

/*============================================================================
 * ТАЙМИНГИ
 *============================================================================*/
#define LV_DEF_REFR_PERIOD  33    /* ~30 FPS */
#define LV_DPI_DEF          130

/*============================================================================
 * ЛОГИ И ПРОВЕРКИ
 *============================================================================*/
#define LV_USE_LOG      1
#define LV_LOG_LEVEL    LV_LOG_LEVEL_WARN
#define LV_USE_ASSERT_NULL   1
#define LV_USE_ASSERT_MALLOC 1
#define LV_USE_ASSERT_OBJ    1

/*============================================================================
 * ВИДЖЕТЫ (включаем только нужное)
 *============================================================================*/
#define LV_USE_LABEL     1
#define LV_USE_BUTTON    1
#define LV_USE_IMAGE     1
#define LV_USE_LIST      1
#define LV_USE_BAR       1
#define LV_USE_SLIDER    1
#define LV_USE_SWITCH    1
#define LV_USE_ARC       1
#define LV_USE_TEXTAREA  1
#define LV_USE_KEYBOARD  1
#define LV_USE_MSGBOX    1
#define LV_USE_TABLE     1

/*============================================================================
 * ШРИФТЫ
 *============================================================================*/
#define LV_FONT_MONTSERRAT_12  0
#define LV_FONT_MONTSERRAT_14  0
#define LV_FONT_MONTSERRAT_16  1
#define LV_FONT_MONTSERRAT_20  0
#define LV_FONT_MONTSERRAT_24  1
#define LV_FONT_MONTSERRAT_40  1
#define LV_FONT_CUSTOM_DECLARE  LV_FONT_DECLARE(font_cyr_14)
#define LV_FONT_DEFAULT        &font_cyr_14

/*============================================================================
 * ДЕМО И ПРИМЕРЫ (отключены)
 *============================================================================*/
#define LV_USE_DEMO_WIDGETS             0
#define LV_USE_DEMO_BENCHMARK           0
#define LV_USE_DEMO_STRESS              0
#define LV_USE_DEMO_MUSIC               0
#define LV_USE_DEMO_KEYPAD_AND_ENCODER  0
#define LV_USE_DEMO_RENDER              0
#define LV_USE_DEMO_MULTILANG           0
#define LV_USE_DEMO_TRANSFORM           0
#define LV_USE_DEMO_SCROLL              0
#define LV_USE_DEMO_FLEX_LAYOUT         0
#define LV_USE_DEMO_VECTOR_GRAPHIC      0

/*============================================================================
 * ОС И ПЕРИФЕРИЯ
 *============================================================================*/
/* LVGL будет вызывать наш callback для тика. */
/* Используем esp_timer — определим в lv_port_disp.c */
#define LV_TICK_CUSTOM 1
#define LV_TICK_CUSTOM_INCLUDE "esp_timer.h"
#define LV_TICK_CUSTOM_SYS_TIME_EXPR ((int32_t)(esp_timer_get_time() / 1000))

#endif /* LV_CONF_H */
#endif /* End of "Content enable" */