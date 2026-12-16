#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

// ============================================================
// Общие UI-виджеты (единая точка для кнопок/стилей).
// Вынесено из экранов (устранение дублей).
// ============================================================

// Убрать оформление темы (фон/рамка/тень) — базовый стиль кнопок.
void ui_strip_style(lv_obj_t *obj);

// Кнопки навигации (нижний край, 90x24, серые, шрифт 16):
lv_obj_t *ui_nav_button_right(lv_obj_t *parent, const char *label, lv_event_cb_t cb); // правый (в полосе)
lv_obj_t *ui_nav_button_left(lv_obj_t *parent, const char *label, lv_event_cb_t cb);  // левый (в полосе)
lv_obj_t *ui_back_button(lv_obj_t *parent, lv_event_cb_t cb);                         // "< Back" (правый, в полосе)
// Варианты БЕЗ полосы (на экране, BOTTOM_RIGHT/LEFT, отступ -10):
lv_obj_t *ui_nav_button_br(lv_obj_t *parent, const char *label, lv_event_cb_t cb);    // правый низ экрана
lv_obj_t *ui_back_button_br(lv_obj_t *parent, lv_event_cb_t cb);                      // "< Back" (правый низ экрана)
lv_obj_t *ui_about_button(lv_obj_t *parent, lv_event_cb_t cb);                        // "About" (левый низ экрана, красный)

// Кнопка меню/сетки (шрифт 16). x,y,w,h — позиция от центра и размер.
void ui_menu_button(lv_obj_t *parent, const char *text, lv_event_cb_t cb,
                    int x_offset, int y_offset, int width, int height);

// Широкая одиночная кнопка (260x40, по центру).
void ui_wide_button(lv_obj_t *parent, const char *text, lv_event_cb_t cb, int y_offset);

#ifdef __cplusplus
}
#endif
