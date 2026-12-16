#include "theme.h"

LV_FONT_DECLARE(font_cyr_14)

// ------------------------------------------------------------
// Инициализация темы LVGL
// ------------------------------------------------------------
void theme_init(void) {
    lv_display_t *disp = lv_display_get_default();
    if (!disp) return;

    lv_theme_t *th = lv_theme_default_init(
        disp,
        lv_color_hex(THEME_COLOR_PATH),    // primary (акцент)
        lv_color_hex(THEME_COLOR_ICON),    // secondary
        false,                              // светлая тема (не тёмная)
        &font_cyr_14                        // шрифт для всего UI
    );

    lv_display_set_theme(disp, th);
}