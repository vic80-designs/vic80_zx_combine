#include "screen_main_menu.h"
#include "screen_file_browser.h"
#include "ui.h"
#include "theme.h"
#include "version.h"
#include "build_config.h"
#include "ui_widgets.h"
#include "screen_tape_player.h"
#include "screen_settings.h" // <-- Добавили на всякий случай, если нужно
#include "tape_player.h"

#include "lvgl.h"
#include "esp_log.h"
#include <stdio.h>

static const char *TAG = "menu";

// ------------------------------------------------------------
// Обработчики кнопок
// ------------------------------------------------------------
#if ZX_SHOW_TAPE
static void btn_tape_cb(lv_event_t *e) {
    (void)e;
    tape_player_play_click();
    screen_tape_player_show(NULL);
}
#endif

#if ZX_SHOW_DISK
static void btn_disk_cb(lv_event_t *e) {
    (void)e;
    ESP_LOGI(TAG, "Disk Drive (not implemented, v1.1.0)");
    tape_player_play_click();
}
#endif

// НОВОЕ: Открывает браузер в режиме просмотра картинок
static void btn_viewer_cb(lv_event_t *e) {
    (void)e;
    ESP_LOGI(TAG, "Opening Viewer");
    tape_player_play_click();
    ui_show_file_browser(BROWSER_CTX_VIEWER); 
}

static void btn_settings_cb(lv_event_t *e) {
    (void)e;
    tape_player_play_click();
    screen_settings_show();
}

// ------------------------------------------------------------
// (Кнопка меню вынесена в ui_widgets: ui_menu_button)
// ------------------------------------------------------------

// ------------------------------------------------------------
// Показать главное меню
// ------------------------------------------------------------
void screen_main_menu_show(void) {
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);
    lv_obj_set_style_bg_color(scr, lv_color_hex(THEME_COLOR_BG), 0);

    // Заголовок: имя + автор + версия
    lv_obj_t *title = lv_label_create(scr);
    char title_text[64];
    snprintf(title_text, sizeof(title_text), "ZX Combine by vic80 %s", ZX_COMBINE_VERSION);
    lv_label_set_text(title, title_text);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(THEME_COLOR_PATH), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 10);

    // --------------------------------------------------------
    // Раскладка кнопок: шаг между центрами = 50px (как раньше).
    //   4 кнопки: -60 / -10 /  40 /  90
    //   3 кнопки: -50 /   0 /  50   (блок по центру экрана)
    // Устройство (Tape/Disk) всегда верхней кнопкой.
    // --------------------------------------------------------
    typedef struct { const char *text; lv_event_cb_t cb; } menu_item_t;
    menu_item_t items[4];
    int n = 0;

#if ZX_SHOW_TAPE
    items[n].text = "Tape Player"; items[n].cb = btn_tape_cb; n++;
#endif
#if ZX_SHOW_DISK
    items[n].text = "Disk Drive";  items[n].cb = btn_disk_cb; n++;
#endif
    items[n].text = "Viewer";   items[n].cb = btn_viewer_cb;   n++;
    items[n].text = "Settings"; items[n].cb = btn_settings_cb; n++;

    static const int y4[4] = { -60, -10,  40,  90 };
    static const int y3[3] = { -50,   0,  50 };

    for (int i = 0; i < n; i++) {
        int y = (n == 4) ? y4[i] : y3[i];
        ui_menu_button(scr, items[i].text, items[i].cb, 0, y, 260, 40);
    }

    ESP_LOGI(TAG, "Main menu shown (%d buttons)", n);
}