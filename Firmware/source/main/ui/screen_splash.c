#include "version.h"
#include "screen_splash.h"
#include "build_config.h"
#include "ui.h"
#include "theme.h"

#include "lvgl.h"
#include "esp_log.h"

LV_FONT_DECLARE(font_cyr_14)

static const char *TAG = "splash";

// ------------------------------------------------------------
// Анимация появления (fade-in): прозрачность объекта 0..255
// ------------------------------------------------------------
static void fade_in_cb(void *var, int32_t value) {
    lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)value, 0);
}

static void start_fade_in(lv_obj_t *obj, uint32_t duration, uint32_t delay) {
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_exec_cb(&a, fade_in_cb);
    lv_anim_set_values(&a, 0, LV_OPA_COVER);
    lv_anim_set_duration(&a, duration);
    lv_anim_set_delay(&a, delay);
    lv_anim_start(&a);
}

// ------------------------------------------------------------
// Таймер: через 2.5 сек перейти в главное меню
// ------------------------------------------------------------
static void splash_done_cb(lv_timer_t *timer) {
    (void)timer;
    ESP_LOGI(TAG, "Splash done -> main menu");
    ui_show_main_menu();
}

// ------------------------------------------------------------
// Показать splash-экран
// ------------------------------------------------------------
void screen_splash_show(void) {
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);
    lv_obj_set_style_bg_color(scr, lv_color_hex(THEME_COLOR_BG), 0);

    // Главный заголовок (крупно, синий)
    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "ZX Combine");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_40, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(THEME_COLOR_PATH), 0);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -30);

    // Подзаголовок
    lv_obj_t *sub = lv_label_create(scr);
    lv_label_set_text(sub, ZX_EDITION_LABEL);
    lv_obj_set_style_text_font(sub, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(THEME_COLOR_BAR_TEXT), 0);
    lv_obj_align(sub, LV_ALIGN_CENTER, 0, 15);

    // Автор (крупно, синий)
    lv_obj_t *author = lv_label_create(scr);
    lv_label_set_text(author, "by vic80");
    lv_obj_set_style_text_font(author, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(author, lv_color_hex(THEME_COLOR_PATH), 0);
    lv_obj_align(author, LV_ALIGN_CENTER, 0, 48);

    // Версия (серая, внизу)
    lv_obj_t *ver = lv_label_create(scr);
    lv_label_set_text(ver, ZX_COMBINE_VERSION);
    lv_obj_set_style_text_color(ver, lv_color_hex(THEME_COLOR_MUTED), 0);
    lv_obj_align(ver, LV_ALIGN_BOTTOM_MID, 0, -20);

    // Fade-in: каскадное появление (заголовок -> подзаголовок -> автор -> версия)
    // Анимации (<=800+300 мс) гарантированно завершатся до таймера (3500 мс).
    start_fade_in(title,  600, 0);
    start_fade_in(sub,    600, 400);
    start_fade_in(author, 600, 800);
    start_fade_in(ver,    600, 1100);

    // Таймер на 3.5 секунды (одноразовый)
    lv_timer_t *t = lv_timer_create(splash_done_cb, 3500, NULL);
    lv_timer_set_repeat_count(t, 1);

    ESP_LOGI(TAG, "Splash shown");
}