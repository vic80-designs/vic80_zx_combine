#include "ui_widgets.h"
#include "theme.h"

// ------------------------------------------------------------
// Убрать оформление темы
// ------------------------------------------------------------
void ui_strip_style(lv_obj_t *obj) {
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_border_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_set_style_outline_width(obj, 0, 0);
    lv_obj_set_style_outline_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_set_style_shadow_opa(obj, LV_OPA_TRANSP, 0);
}

// ------------------------------------------------------------
// Базовая навигационная кнопка (90x24), позиция задаётся align
// ------------------------------------------------------------
static lv_obj_t *nav_button_common(lv_obj_t *parent, const char *label, lv_event_cb_t cb,
                                   lv_align_t align, int x_ofs, int y_ofs) {
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, 90, 24);
    lv_obj_align(btn, align, x_ofs, y_ofs);
    ui_strip_style(btn);
    lv_obj_set_style_radius(btn, 4, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(THEME_COLOR_BTN_BG), 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(THEME_COLOR_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *lbl = lv_label_create(btn);
    lv_label_set_text(lbl, label);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(THEME_COLOR_BTN_TEXT), 0);
    lv_obj_center(lbl);
    return btn;
}

lv_obj_t *ui_nav_button_right(lv_obj_t *parent, const char *label, lv_event_cb_t cb) {
    return nav_button_common(parent, label, cb, LV_ALIGN_RIGHT_MID, -3, 0);
}

lv_obj_t *ui_nav_button_left(lv_obj_t *parent, const char *label, lv_event_cb_t cb) {
    return nav_button_common(parent, label, cb, LV_ALIGN_LEFT_MID, 3, 0);
}

lv_obj_t *ui_back_button(lv_obj_t *parent, lv_event_cb_t cb) {
    return ui_nav_button_right(parent, "< Back", cb);
}

// Без полосы — прямо на экране (правый низ)
lv_obj_t *ui_nav_button_br(lv_obj_t *parent, const char *label, lv_event_cb_t cb) {
    return nav_button_common(parent, label, cb, LV_ALIGN_BOTTOM_RIGHT, -10, -10);
}
lv_obj_t *ui_back_button_br(lv_obj_t *parent, lv_event_cb_t cb) {
    return ui_nav_button_br(parent, "< Back", cb);
}

// ------------------------------------------------------------
// Кнопка About (левый низ экрана, выделена красным)
// ------------------------------------------------------------
lv_obj_t *ui_about_button(lv_obj_t *parent, lv_event_cb_t cb) {
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, 90, 24);
    lv_obj_align(btn, LV_ALIGN_BOTTOM_LEFT, 10, -10);
    ui_strip_style(btn);
    lv_obj_set_style_radius(btn, 4, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(THEME_COLOR_ABOUT), 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(THEME_COLOR_ABOUT_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *lbl = lv_label_create(btn);
    lv_label_set_text(lbl, "About");
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(THEME_COLOR_BTN_TEXT), 0);
    lv_obj_center(lbl);
    return btn;
}

// ------------------------------------------------------------
// Кнопка меню/сетки (параметры позиции и размера)
// ------------------------------------------------------------
void ui_menu_button(lv_obj_t *parent, const char *text, lv_event_cb_t cb,
                    int x_offset, int y_offset, int width, int height) {
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, width, height);
    lv_obj_align(btn, LV_ALIGN_CENTER, x_offset, y_offset);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *label = lv_label_create(btn);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_16, 0);
    lv_obj_center(label);
}

// ------------------------------------------------------------
// Широкая одиночная кнопка (260x40, по центру)
// ------------------------------------------------------------
void ui_wide_button(lv_obj_t *parent, const char *text, lv_event_cb_t cb, int y_offset) {
    ui_menu_button(parent, text, cb, 0, y_offset, 260, 40);
}
