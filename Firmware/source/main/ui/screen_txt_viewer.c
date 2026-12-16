#include "screen_txt_viewer.h"
#include "ui.h"
#include "theme.h"
#include "ui_widgets.h"
#include "txt_parser.h"
#include "tape_player.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include <string.h>
#include <stdio.h>
#include "lvgl.h"

// Объявляем шрифт
LV_FONT_DECLARE(font_cyr_14);

static const char *TAG = "txt_viewer";

static char *s_txt_buf = NULL;
static char s_current_path[512] = {0};
static txt_encoding_t s_current_enc = TXT_ENC_CP1251; // По умолчанию CP1251
static lv_obj_t *s_label = NULL;
static lv_obj_t *s_btn_enc = NULL;

static void update_text(void) {
    if (s_txt_buf) {
        heap_caps_free(s_txt_buf);
        s_txt_buf = NULL;
    }
    s_txt_buf = txt_load_and_convert(s_current_path, s_current_enc);
    
    if (s_label) {
        if (s_txt_buf) {
            lv_label_set_text(s_label, s_txt_buf);
        } else {
            lv_label_set_text(s_label, "Error loading file.");
        }
    }
}

static void on_enc_click(lv_event_t *e) {
    tape_player_play_click();
    s_current_enc = (s_current_enc + 1) % 3; // Циклический переход UTF8 -> CP1251 -> CP866
    
    const char *names[] = {"UTF-8", "CP1251", "CP866"};
    lv_obj_t *lbl = lv_obj_get_child(s_btn_enc, 0);
    if (lbl) lv_label_set_text(lbl, names[s_current_enc]);
    
    update_text();
}

static void cleanup_viewer(void) {
    if (s_txt_buf) {
        heap_caps_free(s_txt_buf);
        s_txt_buf = NULL;
    }
    s_label = NULL;
    s_btn_enc = NULL;
}

static void on_screen_delete(lv_event_t *e) {
    cleanup_viewer();
}

static void on_back_click(lv_event_t *e) {
    tape_player_play_click();
    // Просто переходим, очистка памяти произойдет автоматически 
    // в on_screen_delete при удалении экрана
    ui_show_file_browser(BROWSER_CTX_VIEWER);
}

// (strip_theme_style → ui_strip_style из ui_widgets, №2)

void screen_txt_viewer_show(const char *path) {
    snprintf(s_current_path, sizeof(s_current_path), "%s", path);
    s_current_enc = TXT_ENC_CP1251; // Сброс на дефолт при открытии

    // Загружаем текст
    if (s_txt_buf) heap_caps_free(s_txt_buf);
    s_txt_buf = txt_load_and_convert(s_current_path, s_current_enc);

    // Экран
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(TXTVIEW_BG), 0); // Белый фон
    lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);

    // Область для текста (скроллируемая)
    lv_obj_t *cont = lv_obj_create(scr);
    lv_obj_set_size(cont, 320, 200);
    lv_obj_align(cont, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_opa(cont, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(cont, 0, 0);
    lv_obj_set_style_pad_all(cont, 6, 0);
    lv_obj_set_scrollbar_mode(cont, LV_SCROLLBAR_MODE_AUTO);
    // Включаем прокрутку свайпом
    lv_obj_add_flag(cont, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(cont, LV_DIR_VER);

    s_label = lv_label_create(cont);
    lv_label_set_text(s_label, s_txt_buf ? s_txt_buf : "Error loading file.");
    lv_obj_set_width(s_label, lv_pct(100));
    lv_label_set_long_mode(s_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(s_label, lv_color_hex(TXTVIEW_TEXT), 0); // Чёрный текст
    lv_obj_set_style_text_font(s_label, &font_cyr_14, 0);

    // Нижняя панель (единообразно с screen_file_browser.c)
    lv_obj_t *bottom_bar = lv_obj_create(scr);
    lv_obj_set_size(bottom_bar, 320, 30);
    lv_obj_align(bottom_bar, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(bottom_bar, lv_color_hex(THEME_COLOR_STATUSBAR), 0);
    lv_obj_set_style_bg_opa(bottom_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(bottom_bar, 0, 0);
    lv_obj_set_style_radius(bottom_bar, 0, 0);
    lv_obj_set_style_pad_all(bottom_bar, 2, 0);
    lv_obj_set_scrollbar_mode(bottom_bar, LV_SCROLLBAR_MODE_OFF);

    // Кнопка кодировки (слева)
    s_btn_enc = lv_button_create(bottom_bar);
    lv_obj_set_size(s_btn_enc, 90, 24);
    lv_obj_align(s_btn_enc, LV_ALIGN_LEFT_MID, 3, 0);
    ui_strip_style(s_btn_enc);
    lv_obj_set_style_radius(s_btn_enc, 4, 0);
    lv_obj_set_style_bg_opa(s_btn_enc, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_btn_enc, lv_color_hex(THEME_COLOR_BTN_BG), 0);
    lv_obj_set_style_bg_color(s_btn_enc, lv_color_hex(THEME_COLOR_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_event_cb(s_btn_enc, on_enc_click, LV_EVENT_CLICKED, NULL);
    
    lv_obj_t *lbl_enc = lv_label_create(s_btn_enc);
    const char *names[] = {"UTF-8", "CP1251", "CP866"};
    lv_label_set_text(lbl_enc, names[s_current_enc]);
    lv_obj_set_style_text_color(lbl_enc, lv_color_hex(THEME_COLOR_BTN_TEXT), 0);
    lv_obj_center(lbl_enc);

    // Кнопка Back (справа)
    lv_obj_t *btn_back = lv_button_create(bottom_bar);
    lv_obj_set_size(btn_back, 90, 24);
    lv_obj_align(btn_back, LV_ALIGN_RIGHT_MID, -3, 0);
    ui_strip_style(btn_back);
    lv_obj_set_style_radius(btn_back, 4, 0);
    lv_obj_set_style_bg_opa(btn_back, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn_back, lv_color_hex(THEME_COLOR_BTN_BG), 0);
    lv_obj_set_style_bg_color(btn_back, lv_color_hex(THEME_COLOR_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn_back, on_back_click, LV_EVENT_CLICKED, NULL);
    
    lv_obj_t *lbl_back = lv_label_create(btn_back);
    lv_label_set_text(lbl_back, "< Back");
    lv_obj_set_style_text_color(lbl_back, lv_color_hex(THEME_COLOR_BTN_TEXT), 0);
    lv_obj_center(lbl_back);

    // Безопасная очистка памяти при удалении экрана
    lv_obj_add_event_cb(scr, on_screen_delete, LV_EVENT_DELETE, NULL);
}