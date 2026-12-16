#include "screen_settings.h"
#include "screen_about.h"
#include "ui_widgets.h"
#include "config.h"
#include "ui.h"
#include "theme.h"
#include "build_config.h"
#include "lvgl.h"
#include "esp_log.h"
#include "esp_system.h"
#include "tape_player.h"
#include "hal_backlight.h"
#include "hal_touch.h"
#include "hal_lcd_rot.h"
#include "icons.h"

static const char *TAG = "settings";

// Переменные
static lv_obj_t *s_icon_bright = NULL;
static lv_obj_t *s_icon_vol = NULL;
static lv_obj_t *s_slider_vol = NULL;
#if ZX_SHOW_TAPE
static lv_obj_t *s_pause_val_label = NULL;
#endif

static void save_all_settings(void) {
    config_save_all();
}

// ------------------------------------------------------------
// Хелперы (menu/nav/back/about/strip — в ui_widgets, №2). Здесь только switch.
// ------------------------------------------------------------
static lv_obj_t* create_setting_switch(lv_obj_t *parent, const char *label_text, int y_offset, bool initial_state) {
    lv_obj_t *lbl = lv_label_create(parent);
    lv_label_set_text(lbl, label_text);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
    lv_obj_align(lbl, LV_ALIGN_TOP_LEFT, 20, y_offset);
    lv_obj_t *sw = lv_switch_create(parent);
    lv_obj_set_size(sw, 40, 20);
    lv_obj_align(sw, LV_ALIGN_TOP_RIGHT, -20, y_offset - 2);
    if (initial_state) lv_obj_add_state(sw, LV_STATE_CHECKED);
    return sw;
}

// ------------------------------------------------------------
// ЭКРАН 1: Главное меню настроек (5 кнопок)
// ------------------------------------------------------------
static void on_back_to_menu(lv_event_t *e) {
    tape_player_play_click();
    ui_show_main_menu();
}

static void on_btn_video(lv_event_t *e) { tape_player_play_click(); screen_settings_show_video(); }
static void on_btn_audio(lv_event_t *e) { tape_player_play_click(); screen_settings_show_audio(); }
#if ZX_SHOW_TAPE
static void on_btn_tape(lv_event_t *e)  { tape_player_play_click(); screen_settings_show_tape(); }
#endif
#if ZX_SHOW_DISK
static void on_btn_disk(lv_event_t *e)  {
    (void)e;
    tape_player_play_click();
    ESP_LOGI(TAG, "Disk Drive (not implemented yet)"); // без реакции (экран = будущее, v1.2)
}
#endif
static void on_btn_calib(lv_event_t *e) { tape_player_play_click(); screen_settings_show_calibration(); }
static void on_btn_rotate(lv_event_t *e) { tape_player_play_click(); screen_settings_show_rotate(); }
static void on_btn_screen_options(lv_event_t *e) { tape_player_play_click(); screen_settings_show_screen_options(); }
static void on_btn_platform(lv_event_t *e) { tape_player_play_click(); screen_settings_show_platform(); }

static void on_btn_about(lv_event_t *e) {
    tape_player_play_click();
    screen_about_show();
}

void screen_settings_show(void) {
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(THEME_COLOR_BG), 0);
    lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);

    // Заголовок (Y=10)
    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "Settings");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(THEME_COLOR_PATH), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 10);

    // --- Сетка (сжата по высоте: 4 ряда + Target Platform) ---
    // Ряд 1 (Y = -58) — общие настройки
    ui_menu_button(scr, "Video", on_btn_video, -75, -58, 140, 32);
    ui_menu_button(scr, "Audio", on_btn_audio,  75, -58, 140, 32);

    // Ряд 2 (Y = -20) — устройственные кнопки (Tape/Disk).
    // Полный комбайн -> две кнопки (-75/+75). Одно устройство -> одна по центру.
    {
        const char *dev_text[2]; lv_event_cb_t dev_cb[2]; int dn = 0;
#if ZX_SHOW_TAPE
        dev_text[dn] = "Tape Player"; dev_cb[dn] = on_btn_tape; dn++;
#endif
#if ZX_SHOW_DISK
        dev_text[dn] = "Disk Drive";  dev_cb[dn] = on_btn_disk; dn++;
#endif
        if (dn == 2) {
            ui_menu_button(scr, dev_text[0], dev_cb[0], -75, -20, 140, 32);
            ui_menu_button(scr, dev_text[1], dev_cb[1],  75, -20, 140, 32);
        } else if (dn == 1) {
            ui_menu_button(scr, dev_text[0], dev_cb[0], 0, -20, 140, 32); // одна по центру
        }
    }

    // Ряд 3 (Y = 18) — целевая платформа (задел мультиплатформенности)
    ui_menu_button(scr, "Target Platform", on_btn_platform, 0, 18, 140, 32);

    // Ряд 4 (Y = 56) — сервисные операции (настройка под железо): подменю
    ui_menu_button(scr, "Screen Options", on_btn_screen_options, 0, 56, 140, 32);

    // Кнопка выхода в главное меню (единообразная, правый низ)
    ui_nav_button_br(scr, "MENU", on_back_to_menu);
    // About (левый низ, выделена)
    ui_about_button(scr, on_btn_about);
}

// ------------------------------------------------------------
// ЭКРАН 2: Video
// ------------------------------------------------------------
static void on_back_to_settings(lv_event_t *e) { tape_player_play_click(); screen_settings_show(); }
static void on_brightness_released(lv_event_t *e) { save_all_settings(); }
static void on_volume_released(lv_event_t *e) { save_all_settings(); }

static void update_bright_icon(int val) {
    if (!s_icon_bright) return;
    const void *src = &icon_bright_high;
    if (val <= 40) src = &icon_bright_low;
    else if (val <= 70) src = &icon_bright_med;
    lv_image_set_src(s_icon_bright, src);
}

static void on_brightness_changed(lv_event_t *e) {
    int val = lv_slider_get_value(lv_event_get_target(e));
    hal_backlight_set(val);
    update_bright_icon(val);
}

static void on_zx_border_changed(lv_event_t *e) {
    lv_obj_t *sw = lv_event_get_target(e);
    tape_player_set_zx_border(lv_obj_has_state(sw, LV_STATE_CHECKED));
    tape_player_play_click();
    save_all_settings();
}

// Прозрачность watermark: обновление при движении ползунка
static void on_watermark_changed(lv_event_t *e) {
    int val = lv_slider_get_value(lv_event_get_target(e));
    tape_player_set_watermark_opa((uint8_t)val);
}
static void on_watermark_released(lv_event_t *e) {
    save_all_settings();
}

void screen_settings_show_video(void) {
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(THEME_COLOR_BG), 0);
    lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);

    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "Display Settings");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(THEME_COLOR_PATH), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 10);

    lv_obj_t *lbl_bright = lv_label_create(scr);
    lv_label_set_text(lbl_bright, "Display Brightness");
    lv_obj_set_style_text_font(lbl_bright, &lv_font_montserrat_16, 0);
    lv_obj_align(lbl_bright, LV_ALIGN_TOP_LEFT, 20, 40);

    s_icon_bright = lv_image_create(scr);
    lv_obj_align(s_icon_bright, LV_ALIGN_TOP_LEFT, 20, 62);
    lv_obj_set_style_image_recolor(s_icon_bright, lv_color_hex(THEME_COLOR_ICON_ACTIVE), 0);
    lv_obj_set_style_image_recolor_opa(s_icon_bright, LV_OPA_COVER, 0);

    lv_obj_t *slider = lv_slider_create(scr);
    lv_obj_set_width(slider, 230);
    lv_slider_set_range(slider, 10, 100);
    lv_slider_set_value(slider, hal_backlight_get(), LV_ANIM_OFF);
    lv_obj_align(slider, LV_ALIGN_TOP_LEFT, 60, 68);
    lv_obj_add_event_cb(slider, on_brightness_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(slider, on_brightness_released, LV_EVENT_RELEASED, NULL); 

    // Прозрачность watermark в браузере (0..100 %)
    lv_obj_t *lbl_wm = lv_label_create(scr);
    lv_label_set_text(lbl_wm, "Watermark Opacity");
    lv_obj_set_style_text_font(lbl_wm, &lv_font_montserrat_16, 0);
    lv_obj_align(lbl_wm, LV_ALIGN_TOP_LEFT, 20, 100);

    lv_obj_t *slider_wm = lv_slider_create(scr);
    lv_obj_set_width(slider_wm, 230);
    lv_slider_set_range(slider_wm, 0, 100);
    lv_slider_set_value(slider_wm, tape_player_get_watermark_opa(), LV_ANIM_OFF);
    lv_obj_align(slider_wm, LV_ALIGN_TOP_LEFT, 60, 128);
    lv_obj_add_event_cb(slider_wm, on_watermark_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(slider_wm, on_watermark_released, LV_EVENT_RELEASED, NULL);

    // Свитч ZX Border (управление имитацией бордюра)
    lv_obj_t *sw_border = create_setting_switch(scr, "ZX Border (Viewer)", 160, tape_player_get_zx_border());
    lv_obj_add_event_cb(sw_border, on_zx_border_changed, LV_EVENT_VALUE_CHANGED, NULL);

    // Кнопка Back (единообразная, правый низ)
    ui_back_button_br(scr, on_back_to_settings);

    update_bright_icon(hal_backlight_get());
}

// ------------------------------------------------------------
// ЭКРАН 3: Audio (Только звук)
// ------------------------------------------------------------
static void on_volume_changed(lv_event_t *e) {
    int val = lv_slider_get_value(lv_event_get_target(e));
    tape_player_set_volume(val);
    if (s_icon_vol) {
        const void *src = &icon_vol_high;
        if (val == 0) src = &icon_vol_mute;
        else if (val <= 33) src = &icon_vol_low;
        else if (val <= 66) src = &icon_vol_med;
        lv_image_set_src(s_icon_vol, src);
    }
}

static void on_volume_icon_click(lv_event_t *e) {
    tape_player_play_click();
    tape_player_toggle_mute();
    if (s_slider_vol) lv_slider_set_value(s_slider_vol, tape_player_get_volume(), LV_ANIM_OFF);
    if (s_icon_vol) {
        const void *src = &icon_vol_high;
        int val = tape_player_get_volume();
        if (val == 0) src = &icon_vol_mute;
        else if (val <= 33) src = &icon_vol_low;
        else if (val <= 66) src = &icon_vol_med;
        lv_image_set_src(s_icon_vol, src);
    }
}

static void on_tape_sound_changed(lv_event_t *e) {
    tape_player_set_tape_sound(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
    tape_player_play_click();
    save_all_settings();
}

static void on_ui_sound_changed(lv_event_t *e) {
    bool state = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    tape_player_set_ui_sound(state);
    if (state) tape_player_play_click();
    save_all_settings();
}

void screen_settings_show_audio(void) {
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(THEME_COLOR_BG), 0);
    lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);

    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "Audio Settings");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(THEME_COLOR_PATH), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 10);

    lv_obj_t *lbl_vol = lv_label_create(scr);
    lv_label_set_text(lbl_vol, "Master Volume");
    lv_obj_set_style_text_font(lbl_vol, &lv_font_montserrat_16, 0);
    lv_obj_align(lbl_vol, LV_ALIGN_TOP_LEFT, 20, 50);

    s_icon_vol = lv_image_create(scr);
    lv_obj_align(s_icon_vol, LV_ALIGN_TOP_LEFT, 20, 75);
    lv_obj_set_style_image_recolor(s_icon_vol, lv_color_hex(THEME_COLOR_ICON_ACTIVE), 0);
    lv_obj_set_style_image_recolor_opa(s_icon_vol, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_icon_vol, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_icon_vol, on_volume_icon_click, LV_EVENT_CLICKED, NULL);

    s_slider_vol = lv_slider_create(scr);
    lv_obj_set_width(s_slider_vol, 230);
    lv_slider_set_range(s_slider_vol, 0, 100);
    lv_slider_set_value(s_slider_vol, tape_player_get_volume(), LV_ANIM_OFF);
    lv_obj_align(s_slider_vol, LV_ALIGN_TOP_LEFT, 60, 82);
    lv_obj_add_event_cb(s_slider_vol, on_volume_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_slider_vol, on_volume_released, LV_EVENT_RELEASED, NULL);

    lv_obj_t *sw_tape = create_setting_switch(scr, "Device Audio (Tape/Disk)", 125, tape_player_get_tape_sound());
    lv_obj_add_event_cb(sw_tape, on_tape_sound_changed, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *sw_ui = create_setting_switch(scr, "Interface Clicks", 160, tape_player_get_ui_sound());
    lv_obj_add_event_cb(sw_ui, on_ui_sound_changed, LV_EVENT_VALUE_CHANGED, NULL);

    // Кнопка Back (единообразная, правый низ)
    ui_back_button_br(scr, on_back_to_settings);

    int vol = tape_player_get_volume();
    const void *vol_src = &icon_vol_high;
    if (vol == 0) vol_src = &icon_vol_mute;
    else if (vol <= 33) vol_src = &icon_vol_low;
    else if (vol <= 66) vol_src = &icon_vol_med;
    lv_image_set_src(s_icon_vol, vol_src);
}

// ------------------------------------------------------------
// ЭКРАН 4: Tape Player (Пауза)
// ------------------------------------------------------------
#if ZX_SHOW_TAPE
static void update_pause_label(void) {
    if (!s_pause_val_label) return;
    char buf[32];
    snprintf(buf, sizeof(buf), "%lu ms", (unsigned long)tape_player_get_pause_ms());
    lv_label_set_text(s_pause_val_label, buf);
}

static void on_pause_plus(lv_event_t *e) {
    tape_player_play_click();
    uint32_t p = tape_player_get_pause_ms();
    if (p < 3000) p += 100;
    tape_player_set_pause_ms(p);
    update_pause_label();
    save_all_settings();
}

static void on_pause_minus(lv_event_t *e) {
    tape_player_play_click();
    uint32_t p = tape_player_get_pause_ms();
    if (p > 200) p -= 100;
    tape_player_set_pause_ms(p);
    update_pause_label();
    save_all_settings();
}

void screen_settings_show_tape(void) {
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(THEME_COLOR_BG), 0);
    lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);

    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "Tape Settings");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(THEME_COLOR_PATH), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 10);

    lv_obj_t *lbl_pause = lv_label_create(scr);
    lv_label_set_text(lbl_pause, "Pause between blocks:");
    lv_obj_set_style_text_font(lbl_pause, &lv_font_montserrat_16, 0);
    lv_obj_align(lbl_pause, LV_ALIGN_TOP_MID, 0, 60);

    lv_obj_t *btn_minus = lv_button_create(scr);
    lv_obj_set_size(btn_minus, 40, 40);
    lv_obj_align(btn_minus, LV_ALIGN_CENTER, -80, 0);
    lv_obj_add_event_cb(btn_minus, on_pause_minus, LV_EVENT_CLICKED, NULL);
    lv_obj_t *lbl_minus = lv_label_create(btn_minus);
    lv_label_set_text(lbl_minus, "-");
    lv_obj_set_style_text_font(lbl_minus, &lv_font_montserrat_16, 0);
    lv_obj_center(lbl_minus);

    s_pause_val_label = lv_label_create(scr);
    lv_obj_set_style_text_font(s_pause_val_label, &lv_font_montserrat_16, 0);
    lv_obj_align(s_pause_val_label, LV_ALIGN_CENTER, 0, 0);
    update_pause_label();

    lv_obj_t *btn_plus = lv_button_create(scr);
    lv_obj_set_size(btn_plus, 40, 40);
    lv_obj_align(btn_plus, LV_ALIGN_CENTER, 80, 0);
    lv_obj_add_event_cb(btn_plus, on_pause_plus, LV_EVENT_CLICKED, NULL);
    lv_obj_t *lbl_plus = lv_label_create(btn_plus);
    lv_label_set_text(lbl_plus, "+");
    lv_obj_set_style_text_font(lbl_plus, &lv_font_montserrat_16, 0);
    lv_obj_center(lbl_plus);

    // Кнопка Back (единообразная, правый низ)
    ui_back_button_br(scr, on_back_to_settings);
}
#endif

// ------------------------------------------------------------
// (ЭКРАН 5: Disk Drive — удалён; в v1.2 будет настоящий экран.
//  Пока «Disk Drive» в Settings просто без реакции — см. on_btn_disk.)
// ------------------------------------------------------------

// ------------------------------------------------------------
// ЭКРАН 6.6: Target Platform (подменю выбора системы/платформы)
// Задел мультиплатформенности. Пока доступна только ZX.
// ------------------------------------------------------------
static void on_platform_changed(lv_event_t *e) {
    lv_obj_t *dd = lv_event_get_target(e);
    uint16_t sel = lv_dropdown_get_selected(dd);
    (void)sel;
    tape_player_play_click();
    // TODO: tape_player_set_system(...) + NVS (когда появятся парсеры др. систем)
    ESP_LOGI(TAG, "Platform -> idx %u (only ZX for now)", sel);
}

void screen_settings_show_platform(void) {
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(THEME_COLOR_BG), 0);
    lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);

    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "Target Platform");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(THEME_COLOR_PATH), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 10);

    // Лейбл + выпадающий список платформ (пока одна — ZX)
    lv_obj_t *lbl = lv_label_create(scr);
    lv_label_set_text(lbl, "Platform:");
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(THEME_COLOR_TEXT), 0);
    lv_obj_align(lbl, LV_ALIGN_TOP_LEFT, 30, 60);

    lv_obj_t *dd = lv_dropdown_create(scr);
    lv_dropdown_set_options(dd, "ZX Spectrum");
    lv_obj_set_width(dd, 200);
    lv_obj_align(dd, LV_ALIGN_TOP_LEFT, 30, 85);
    lv_obj_set_style_text_font(dd, &lv_font_montserrat_16, 0);
    lv_obj_add_event_cb(dd, on_platform_changed, LV_EVENT_VALUE_CHANGED, NULL);
    // Список тоже шрифтом 16
    lv_obj_t *dd_list = lv_dropdown_get_list(dd);
    if (dd_list) lv_obj_set_style_text_font(dd_list, &lv_font_montserrat_16, 0);

    // Кнопка Back — в главное меню Settings
    ui_back_button_br(scr, on_back_to_settings);
}

static void on_back_to_scr_options(lv_event_t *e) { tape_player_play_click(); screen_settings_show_screen_options(); }

void screen_settings_show_screen_options(void) {
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(THEME_COLOR_BG), 0);
    lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);

    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "Screen Options");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(THEME_COLOR_PATH), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 10);

    // Две сервисные операции (редкие, настройка под своё железо) — широкие кнопки
    ui_wide_button(scr, "Calibrate Touch",   on_btn_calib,  -30);
    ui_wide_button(scr, "Rotate Screen 180", on_btn_rotate,  30);

    // Кнопка Back — в главное меню Settings (лесенка: Settings → Screen Options → ...)
    ui_back_button_br(scr, on_back_to_settings);
}

// ------------------------------------------------------------
// ЭКРАН 7: Rotate Display 180° (поворот + обязательная калибровка)
// Симметрично экрану Calibration: предупреждение + кнопка действия.
// ------------------------------------------------------------
static void on_do_rotate(lv_event_t *e) {
    tape_player_play_click();

    // 1. Инвертируем ориентацию и сохраняем в NVS.
    uint8_t new_rot = hal_lcd_get_rotation() ? 0 : 1;
    zx_settings_t s;
    config_load_settings(&s);
    s.rotation = new_rot;
    config_save_settings(&s);

    // 2. Стираем калибровку — при следующей загрузке запустится процедура
    //    калибровки уже в новой ориентации.
    config_erase_touch_calib();

    // 3. Перезагружаемся: main.cpp применит rotation и проведёт калибровку.
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
}

void screen_settings_show_rotate(void) {
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(THEME_COLOR_BG), 0);
    lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);

    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "Rotate Display");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(THEME_COLOR_PATH), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 10);

    lv_obj_t *lbl_warn = lv_label_create(scr);
    lv_label_set_text(lbl_warn,
        "This will rotate the display 180 degrees\n"
        "and reboot. Touch calibration will be\n"
        "required in the new orientation.");
    lv_obj_set_style_text_font(lbl_warn, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_align(lbl_warn, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(lbl_warn, LV_ALIGN_CENTER, 0, -20);

    lv_obj_t *btn_start = lv_button_create(scr);
    lv_obj_set_size(btn_start, 180, 40);
    lv_obj_align(btn_start, LV_ALIGN_CENTER, 0, 50);
    lv_obj_set_style_bg_color(btn_start, lv_color_hex(THEME_COLOR_OK), 0);
    lv_obj_add_event_cb(btn_start, on_do_rotate, LV_EVENT_CLICKED, NULL);
    lv_obj_t *lbl_start = lv_label_create(btn_start);
    lv_label_set_text(lbl_start, "Rotate & Calibrate");
    lv_obj_set_style_text_font(lbl_start, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(lbl_start, lv_color_hex(THEME_COLOR_BTN_TEXT), 0);
    lv_obj_center(lbl_start);

    // Кнопка Back — в подменю Screen Options (лесенка)
    ui_back_button_br(scr, on_back_to_scr_options);
}

// ------------------------------------------------------------
// ЭКРАН 8: Touch Calibration
// ------------------------------------------------------------
static void on_start_calibration(lv_event_t *e) {
    tape_player_play_click();
    if (hal_touch_run_calibration()) {
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
    }
}

void screen_settings_show_calibration(void) {
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(THEME_COLOR_BG), 0);
    lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);

    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "Touch Calibration");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(THEME_COLOR_PATH), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 10);

    lv_obj_t *lbl_warn = lv_label_create(scr);
    lv_label_set_text(lbl_warn, "This will start touch calibration.\nPlease use a stylus to tap the crosses.\nDevice will reboot after.");
    lv_obj_set_style_text_font(lbl_warn, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_align(lbl_warn, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(lbl_warn, LV_ALIGN_CENTER, 0, -20);

    lv_obj_t *btn_start = lv_button_create(scr);
    lv_obj_set_size(btn_start, 160, 40);
    lv_obj_align(btn_start, LV_ALIGN_CENTER, 0, 50);
    lv_obj_set_style_bg_color(btn_start, lv_color_hex(THEME_COLOR_OK), 0);
    lv_obj_add_event_cb(btn_start, on_start_calibration, LV_EVENT_CLICKED, NULL);
    lv_obj_t *lbl_start = lv_label_create(btn_start);
    lv_label_set_text(lbl_start, "Start Calibration");
    lv_obj_set_style_text_font(lbl_start, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(lbl_start, lv_color_hex(THEME_COLOR_BTN_TEXT), 0);
    lv_obj_center(lbl_start);

    // Кнопка Back — в подменю Screen Options (лесенка)
    ui_back_button_br(scr, on_back_to_scr_options);
}