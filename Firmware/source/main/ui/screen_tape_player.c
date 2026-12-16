#include "screen_tape_player.h"
#include "ui.h"
#include "icons.h"
#include "theme.h"
#include "hal_storage.h"
#include "tape_player.h" // Новый модуль
#include "tape_source.h"
#include "config.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"

#include "lvgl.h"
#include "esp_log.h"

#include <string.h>
#include <stdio.h>

static const char *TAG = "player";

// Forward declarations
static void update_block_label(int idx);
static void format_block_line(int idx, bool short_fmt, char *out, size_t out_sz);
static void on_sticker_click(lv_event_t *e);
static void on_select_choice(lv_event_t *e);
static void show_block_modal(void);
static void sticker_flash(void);

// ============================================================
// Параметры кассеты
// ============================================================
#define CASS_X  20
#define CASS_Y  24

// ============================================================
// Состояние UI
// ============================================================
static char        s_image_path[512] = {0};
static tape_info_t *s_tap_info_p = NULL;   // PSRAM (screen_tape_player_init)
#define s_tap_info (*s_tap_info_p)
static bool        s_tap_valid = false;

// Указатели на UI-элементы
static lv_obj_t  *s_modal       = NULL;
static lv_obj_t  *s_cross_l     = NULL;
static lv_obj_t  *s_cross_r     = NULL;
static lv_obj_t  *s_sticker     = NULL;
static lv_obj_t  *s_sticker_lbl = NULL;
static lv_obj_t  *s_bar_block   = NULL;
static lv_obj_t  *s_bar_total   = NULL;

// Таймер обновления UI
static lv_timer_t *s_ui_timer = NULL;
static int s_last_ui_block = -1; // Для отслеживания смены блока
static bool s_select_dismissed = false; // 0x28: пользователь закрыл модалку (отказ)
static int64_t s_bar_anim_cooldown_us = 0;
static int64_t s_jerk_end_time_us = 0;

static lv_obj_t *s_vol_modal       = NULL;
static lv_obj_t *s_vol_icon_bottom = NULL;
static lv_obj_t *s_vol_icon_modal  = NULL;
static lv_obj_t *s_vol_slider      = NULL;

// ------------------------------------------------------------
// Анимация вращения крестика
// ------------------------------------------------------------
static void anim_rotation_cb(void *var, int32_t value) {
    lv_obj_set_style_transform_rotation((lv_obj_t *)var, value, 0);
}

// ------------------------------------------------------------
// Анимация мигания стикера
// ------------------------------------------------------------
static void sticker_bg_anim_cb(void *var, int32_t value) {
    lv_obj_set_style_bg_color((lv_obj_t *)var, lv_color_hex(value), 0);
}

static void sticker_flash(void) {
    if (!s_sticker) return;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_sticker);
    lv_anim_set_exec_cb(&a, sticker_bg_anim_cb);
    lv_anim_set_values(&a, CASS_STICKER_BG, CASS_STICKER_FLASH);
    lv_anim_set_duration(&a, 75);           // 75 мс туда
    lv_anim_set_playback_duration(&a, 75);  // 75 мс обратно
    lv_anim_set_repeat_count(&a, 0);        // одна вспышка
    lv_anim_start(&a);
}

// ------------------------------------------------------------
// Остановить и почистить анимации катушек
// ------------------------------------------------------------
static void cassette_kill_anims(void) {
    if (s_cross_l) { lv_anim_delete(s_cross_l, anim_rotation_cb); s_cross_l = NULL; }
    if (s_cross_r) { lv_anim_delete(s_cross_r, anim_rotation_cb); s_cross_r = NULL; }
}

static void cassette_play_anims(void) {
    if (!s_cross_l || !s_cross_r) return;
    
    lv_anim_t *al = lv_anim_get(s_cross_l, anim_rotation_cb);
    lv_anim_t *ar = lv_anim_get(s_cross_r, anim_rotation_cb);
    
    if (al && ar) {
        lv_anim_resume(al);
        lv_anim_resume(ar);
    } else {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, s_cross_l);
        lv_anim_set_exec_cb(&a, anim_rotation_cb);
        lv_anim_set_values(&a, 3600, 0);
        lv_anim_set_duration(&a, 2000);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_start(&a);

        lv_anim_init(&a);
        lv_anim_set_var(&a, s_cross_r);
        lv_anim_set_exec_cb(&a, anim_rotation_cb);
        lv_anim_set_values(&a, 3600, 0);
        lv_anim_set_duration(&a, 1500);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_start(&a);
    }
}

static void cassette_pause_anims(void) {
    if (!s_cross_l || !s_cross_r) return;
    lv_anim_t *al = lv_anim_get(s_cross_l, anim_rotation_cb);
    lv_anim_t *ar = lv_anim_get(s_cross_r, anim_rotation_cb);
    if (al) lv_anim_pause(al);
    if (ar) lv_anim_pause(ar);
}

static void cassette_stop_anims(void) {
    if (!s_cross_l || !s_cross_r) return;
    lv_anim_delete(s_cross_l, anim_rotation_cb);
    lv_anim_delete(s_cross_r, anim_rotation_cb);
    lv_obj_set_style_transform_rotation(s_cross_l, 0, 0);
    lv_obj_set_style_transform_rotation(s_cross_r, 0, 0);
}

// Останавливает только анимации, НЕ обнуляя указатели на крестики
static void cassette_stop_animations_only(void) {
    if (s_cross_l) lv_anim_delete(s_cross_l, anim_rotation_cb);
    if (s_cross_r) lv_anim_delete(s_cross_r, anim_rotation_cb);
}

// «Рывок» при PREV/NEXT в play: быстрое вращение ~500 мс
static void reel_jerk(void) {
    if (!s_cross_l || !s_cross_r) return;
    cassette_stop_animations_only();
    
    // Запоминаем, что ближайшие 500 мс таймер не должен трогать катушки
    s_jerk_end_time_us = esp_timer_get_time() + 500000; // 500 мс

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_cross_l);
    lv_anim_set_exec_cb(&a, anim_rotation_cb);
    lv_anim_set_values(&a, 3600, 0);
    lv_anim_set_duration(&a, 250);
    lv_anim_set_repeat_count(&a, 1); // 2 оборота за 500 мс
    lv_anim_start(&a);

    lv_anim_init(&a);
    lv_anim_set_var(&a, s_cross_r);
    lv_anim_set_exec_cb(&a, anim_rotation_cb);
    lv_anim_set_values(&a, 3600, 0);
    lv_anim_set_duration(&a, 250);
    lv_anim_set_repeat_count(&a, 1);
    lv_anim_start(&a);
}

// ------------------------------------------------------------
// Таймер обновления UI (каждые 50 мс)
// ------------------------------------------------------------

static void ui_update_timer_cb(lv_timer_t * timer) {
    tape_status_t status;
    tape_player_get_status(&status);

    // Если файл ещё не загружен в UI, но плеер уже его прочитал
    if (!s_tap_valid && status.total_blocks > 0) {
        tape_player_get_info(&s_tap_info);
        if (s_tap_info.count > 0) {
            s_tap_valid = true;
            ESP_LOGI(TAG, "Loaded image: %s (%d blocks)", s_image_path, s_tap_info.count);
            update_block_label(status.ui_block);
        }
    }

    int64_t now = esp_timer_get_time();
    bool block_changed = (status.ui_block != s_last_ui_block) && (s_last_ui_block != -1);

    if (block_changed) {
        // Плавный сброс bar_block и smooth переход bar_total (200 мс)
        if (s_bar_block) lv_bar_set_value(s_bar_block, 0, LV_ANIM_ON);
        if (s_bar_total) lv_bar_set_value(s_bar_total, status.total_progress_pct, LV_ANIM_ON);
        s_bar_anim_cooldown_us = now + 200000; // 200 мс не трогаем бары

        update_block_label(status.ui_block);
        sticker_flash();
    } else if (now >= s_bar_anim_cooldown_us) {
        // Обычное непрерывное обновление (follow status)
        if (s_bar_block) lv_bar_set_value(s_bar_block, status.block_progress_pct, LV_ANIM_OFF);
        if (s_bar_total) lv_bar_set_value(s_bar_total, status.total_progress_pct, LV_ANIM_OFF);
    }
    // Иначе — анимация идёт, не трогаем

    s_last_ui_block = status.ui_block;

    // Сброс «отказа» при смене блока (новый SELECT → модалку можно показать).
    if (block_changed) s_select_dismissed = false;

    // 0x28: плеер ушёл в PAUSED на SELECT-блоке → авто-показ модалки выбора.
    // Если пользователь закрыл модалку (отказ) — не переоткрываем.
    if (status.state == TAPE_STATE_PAUSED && s_tap_valid && !s_select_dismissed &&
        status.current_block >= 0 && status.current_block < s_tap_info.count &&
        s_tap_info.blocks[status.current_block].step == TAPE_STEP_SELECT) {
        if (!s_modal) show_block_modal();
    }

    // Катушки: WAITING теперь тоже «крутятся» (лента идёт)
    if (now < s_jerk_end_time_us) {
        // Ждем завершения рывка, не трогаем анимации
    } else {
        if (status.state == TAPE_STATE_PLAYING || status.state == TAPE_STATE_WAITING) {
            cassette_play_anims();
        } else if (status.state == TAPE_STATE_PAUSED) {
            cassette_pause_anims();
        } else {
            cassette_stop_anims();
        }
    }
}

// ------------------------------------------------------------
// Форматирование строки блока
// ------------------------------------------------------------
static void format_block_line(int idx, bool short_fmt, char *out, size_t out_sz) {
    (void)short_fmt;
    if (!out || out_sz == 0) return;
    if (idx < 0 || idx >= s_tap_info.count) {
        snprintf(out, out_sz, "EMPTY");
        return;
    }

    // Абсолютный номер (1-based) — как в Spectaculator ("Block N of M").
    int vnum = idx + 1;

    const tape_block_t *b = &s_tap_info.blocks[idx];
    const tape_meta_t  *m = &b->meta;

    switch (b->step) {
        case TAPE_STEP_PLAY: {
            // Сначала — «импульсные» типы (не HDR/DAT): подпись по tzx_id.
            if (b->tzx_id == 0x20) {
                snprintf(out, out_sz, "%d [ Pause %u ms ]", vnum, (unsigned)m->length);
            } else if (b->tzx_id == 0x12) {
                snprintf(out, out_sz, "%d Pure Tone (%u pulses)", vnum, (unsigned)m->length);
            } else if (b->tzx_id == 0x13) {
                snprintf(out, out_sz, "%d Sequence Of Pulses (%u pulses)", vnum, (unsigned)m->length);
            } else if (b->tzx_id == 0x15) {
                snprintf(out, out_sz, "%d Direct Recording (%u bytes)", vnum, (unsigned)m->length);
            } else if (b->tzx_id == 0x18) {
                snprintf(out, out_sz, "%d CSW Recording (%u bytes)", vnum, (unsigned)m->length);
            } else if (b->tzx_id == 0x19) {
                snprintf(out, out_sz, "%d Generalized Data Block (%u bytes)", vnum, (unsigned)m->length);
            } else if (m->kind == TAPE_BLOCK_HDR) {
                switch (m->hdr_type) {
                    case TAPE_HDR_PROGRAM:
                        snprintf(out, out_sz, "%d Program: %s  LINE %u", vnum, m->name, (unsigned)m->param1);
                        break;
                    case TAPE_HDR_CODE:
                        snprintf(out, out_sz, "%d Bytes: %s  CODE %u,%u", vnum, m->name, (unsigned)m->param1, (unsigned)m->length);
                        break;
                    case TAPE_HDR_CHAR_ARRAY:
                        snprintf(out, out_sz, "%d Character array: %s", vnum, m->name);
                        break;
                    case TAPE_HDR_NUM_ARRAY:
                        snprintf(out, out_sz, "%d Number array: %s", vnum, m->name);
                        break;
                    default:
                        snprintf(out, out_sz, "%d Program: %s", vnum, m->name);
                        break;
                }
            } else {
                const char *kind = "Normal Data Block";
                if (b->tzx_id == 0x11)      kind = "Turbo Loading Data Block";
                else if (b->tzx_id == 0x14) kind = "Pure Data Block";
                snprintf(out, out_sz, "%d %s (%u bytes)", vnum, kind, (unsigned)m->length);
            }
            break;
        }
        case TAPE_STEP_IGNORE:
            switch (b->tzx_id) {
                case 0x32: snprintf(out, out_sz, "%d [ Archive Info ]", vnum); break;
                case 0x30: snprintf(out, out_sz, "%d [ %s ]", vnum, m->name); break;
                case 0x2A: snprintf(out, out_sz, "%d [ Stop the tape if in 48K mode ]", vnum); break;
                case 0x2B: snprintf(out, out_sz, "%d Set Signal Level (%s)", vnum, b->signal_level ? "High" : "Low"); break;
                case 0x33: snprintf(out, out_sz, "%d [ Hardware Info ]", vnum); break;
                case 0x35: snprintf(out, out_sz, "%d [ Custom Info ]", vnum); break;
                case 0x28: snprintf(out, out_sz, "%d [ Select Block ]", vnum); break;
                case 0x26: snprintf(out, out_sz, "%d [ Call Sequence ]", vnum); break;
                case 0x5A: snprintf(out, out_sz, "%d [ Merged TZX File ]", vnum); break;
                default:   snprintf(out, out_sz, "%d [ Info ]", vnum); break;
            }
            break;
        case TAPE_STEP_GROUP_START:
            snprintf(out, out_sz, "%d [ Group: %s ]", vnum, m->name);
            break;
        case TAPE_STEP_GROUP_END:
            snprintf(out, out_sz, "%d [ Group End ]", vnum);
            break;
        case TAPE_STEP_JUMP:
            snprintf(out, out_sz, "%d [ Jump To Block %d ]", vnum, idx + (int)b->jump_offset + 1);
            break;
        case TAPE_STEP_LOOP_START:
            snprintf(out, out_sz, "%d [ Loop %u Times ]", vnum, (unsigned)b->loop_count);
            break;
        case TAPE_STEP_LOOP_END:
            snprintf(out, out_sz, "%d [ Loop End ]", vnum);
            break;
        case TAPE_STEP_CALL:
            snprintf(out, out_sz, "%d [ Call Sequence ]", vnum);
            break;
        case TAPE_STEP_RETURN:
            snprintf(out, out_sz, "%d [ Return From Call ]", vnum);
            break;
        case TAPE_STEP_SELECT:
            snprintf(out, out_sz, "%d [ Select Block ]", vnum);
            break;
        case TAPE_STEP_PAUSE:
            snprintf(out, out_sz, "%d [ Stop The Tape ]", vnum);
            break;
        default:
            snprintf(out, out_sz, "%d [ Block ]", vnum);
            break;
    }
}

// ------------------------------------------------------------
// Обновить текст на стикере
// ------------------------------------------------------------
static void update_block_label(int idx) {
    if (!s_sticker_lbl) return;
    char buf[80];
    format_block_line(idx, true, buf, sizeof(buf));
    lv_label_set_text(s_sticker_lbl, buf);
}

// ------------------------------------------------------------
// Обработчики кнопок (отправка команд)
// ------------------------------------------------------------
static void on_eject(lv_event_t *e) {
    tape_player_send_cmd(TAPE_CMD_STOP, NULL, 0);
    cassette_kill_anims();
    ui_show_file_browser(BROWSER_CTX_TAPE);
    tape_player_play_click();
}

static void on_back(lv_event_t *e) {
    tape_player_send_cmd(TAPE_CMD_STOP, NULL, 0);
    cassette_kill_anims();
    ui_show_main_menu();
    tape_player_play_click();
}

static void on_prev(lv_event_t *e) {
    tape_player_send_cmd(TAPE_CMD_PREV, NULL, 0);
    reel_jerk(); // Дергаем всегда
    tape_player_play_click();
}

static void on_next(lv_event_t *e) {
    tape_player_send_cmd(TAPE_CMD_NEXT, NULL, 0);
    reel_jerk(); // Дергаем всегда
    tape_player_play_click();
}

static void on_play(lv_event_t *e) {
    s_select_dismissed = false;   // PLAY = «показать меню выбора снова»
    tape_player_send_cmd(TAPE_CMD_PLAY, NULL, 0);
    tape_player_play_click();
}

static void on_pause(lv_event_t *e) {
    tape_player_send_cmd(TAPE_CMD_PAUSE, NULL, 0);
    tape_player_play_click();
}

static void on_stop(lv_event_t *e) {
    tape_player_send_cmd(TAPE_CMD_STOP, NULL, 0);
    tape_player_play_click();
}

static void on_record(lv_event_t *e) { 
    ESP_LOGI(TAG, "REC (stub, v1.1)"); 
}

// ------------------------------------------------------------
// Хелпер: кнопка управления
// ------------------------------------------------------------
static lv_obj_t* make_ctrl_button(lv_obj_t *parent, const void *icon_src, uint32_t icon_color, lv_event_cb_t cb) {
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, 36, 36);
    lv_obj_set_style_bg_color(btn, lv_color_hex(CASS_CTRL_BTN_BG), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(btn, 6, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_border_width(btn, 0, 0);
    lv_obj_set_style_pad_all(btn, 0, 0);
    lv_obj_set_style_transform_width(btn, -2, LV_STATE_PRESSED);
    lv_obj_set_style_transform_height(btn, -2, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(btn, lv_color_hex(CASS_CTRL_BTN_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *img = lv_image_create(btn);
    lv_image_set_src(img, icon_src);
    lv_obj_set_style_image_recolor(img, lv_color_hex(icon_color), 0);
    lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
    lv_obj_center(img);
    return btn;
}

// ============================================================
// РИСОВАНИЕ КАССЕТЫ (без изменений)
// ============================================================
static lv_obj_t *create_cross(lv_obj_t *reel, int arm_length) {
    lv_obj_t *cross = lv_obj_create(reel);
    lv_obj_set_size(cross, arm_length, arm_length);
    lv_obj_center(cross);
    lv_obj_set_style_bg_opa(cross, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(cross, 0, 0);
    lv_obj_set_style_pad_all(cross, 0, 0);
    lv_obj_set_scrollbar_mode(cross, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(cross, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_transform_pivot_x(cross, arm_length / 2, 0);
    lv_obj_set_style_transform_pivot_y(cross, arm_length / 2, 0);

    lv_obj_t *h = lv_obj_create(cross);
    lv_obj_set_size(h, arm_length, 3);
    lv_obj_center(h);
    lv_obj_set_style_bg_color(h, lv_color_hex(CASS_INK), 0);
    lv_obj_set_style_bg_opa(h, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(h, 0, 0);
    lv_obj_set_style_radius(h, 1, 0);
    lv_obj_set_style_pad_all(h, 0, 0);

    lv_obj_t *v = lv_obj_create(cross);
    lv_obj_set_size(v, 3, arm_length);
    lv_obj_center(v);
    lv_obj_set_style_bg_color(v, lv_color_hex(CASS_INK), 0);
    lv_obj_set_style_bg_opa(v, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(v, 0, 0);
    lv_obj_set_style_radius(v, 1, 0);
    lv_obj_set_style_pad_all(v, 0, 0);
    return cross;
}

static lv_obj_t *create_reel(lv_obj_t *parent) {
    lv_obj_t *reel = lv_obj_create(parent);
    lv_obj_set_size(reel, 48, 48);
    lv_obj_set_style_radius(reel, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(reel, lv_color_hex(CASS_REEL_BG), 0);
    lv_obj_set_style_bg_opa(reel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(reel, 2, 0);
    lv_obj_set_style_border_color(reel, lv_color_hex(CASS_INK), 0);
    lv_obj_set_style_pad_all(reel, 0, 0);
    lv_obj_set_scrollbar_mode(reel, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(reel, LV_OBJ_FLAG_SCROLLABLE);
    return reel;
}

static void create_hole(lv_obj_t *parent, int size, int x_ofs, int y_ofs) {
    lv_obj_t *hole = lv_obj_create(parent);
    lv_obj_set_size(hole, size, size);
    lv_obj_set_style_radius(hole, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(hole, lv_color_hex(CASS_HOLE_BG), 0);
    lv_obj_set_style_bg_opa(hole, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(hole, 2, 0);
    lv_obj_set_style_border_color(hole, lv_color_hex(CASS_INK), 0);
    lv_obj_set_style_pad_all(hole, 0, 0);
    lv_obj_align(hole, LV_ALIGN_CENTER, x_ofs, y_ofs);
}

static void create_screw(lv_obj_t *parent, int x_ofs, int y_ofs) {
    lv_obj_t *screw = lv_obj_create(parent);
    lv_obj_set_size(screw, 9, 9);
    lv_obj_set_style_radius(screw, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(screw, lv_color_hex(CASS_SCREW_BG), 0);
    lv_obj_set_style_bg_opa(screw, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(screw, 0, 0);
    lv_obj_set_style_pad_all(screw, 0, 0);
    lv_obj_align(screw, LV_ALIGN_CENTER, x_ofs, y_ofs);

    lv_obj_t *sh = lv_obj_create(screw);
    lv_obj_set_size(sh, 5, 1);
    lv_obj_center(sh);
    lv_obj_set_style_bg_color(sh, lv_color_hex(CASS_SCREW_SLOT), 0);
    lv_obj_set_style_bg_opa(sh, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(sh, 0, 0);
    lv_obj_set_style_pad_all(sh, 0, 0);

    lv_obj_t *sv = lv_obj_create(screw);
    lv_obj_set_size(sv, 1, 5);
    lv_obj_center(sv);
    lv_obj_set_style_bg_color(sv, lv_color_hex(CASS_SCREW_SLOT), 0);
    lv_obj_set_style_bg_opa(sv, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(sv, 0, 0);
    lv_obj_set_style_pad_all(sv, 0, 0);
}

static void create_trapezoid_block(lv_obj_t *body, int top_w, int bot_w, int top_ofs, int protrusion) {
    const int N = 8;
    int h = protrusion - top_ofs;
    int bar_h = (h + N - 1) / N + 1;

    for (int i = 0; i < N; i++) {
        int bar_w = top_w + (bot_w - top_w) * i / (N - 1);
        int bar_bottom = top_ofs + (h * (i + 1)) / N;
        lv_obj_t *bar = lv_obj_create(body);
        lv_obj_set_size(bar, bar_w, bar_h);
        lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, 0, bar_bottom);
        lv_obj_set_style_bg_color(bar, lv_color_hex(CASS_BODY_BG), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(bar, 0, 0);
        lv_obj_set_style_radius(bar, 0, 0);
        lv_obj_set_style_pad_all(bar, 0, 0);
        lv_obj_set_scrollbar_mode(bar, LV_SCROLLBAR_MODE_OFF);
        lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    }

    int body_h = 146;
    int y_top = body_h + top_ofs;
    int y_bot = body_h + protrusion;
    int x_tl = (280 - top_w) / 2;
    int x_tr = x_tl + top_w;
    int x_bl = (280 - bot_w) / 2;
    int x_br = x_bl + bot_w;

    static lv_point_precise_t pts[5];
    pts[0].x = x_tl; pts[0].y = y_top;
    pts[1].x = x_tr; pts[1].y = y_top;
    pts[2].x = x_br; pts[2].y = y_bot;
    pts[3].x = x_bl; pts[3].y = y_bot;
    pts[4].x = x_tl; pts[4].y = y_top;

    lv_obj_t *line = lv_line_create(body);
    lv_line_set_points(line, pts, 5);
    lv_obj_set_style_line_color(line, lv_color_hex(CASS_INK), 0);
    lv_obj_set_style_line_width(line, 3, 0);
    lv_obj_set_style_line_rounded(line, false, 0);
    lv_obj_set_pos(line, 0, 0);
}

static void create_cassette(lv_obj_t *scr) {
    lv_obj_t *body = lv_obj_create(scr);
    lv_obj_set_size(body, 280, 146);
    lv_obj_align(body, LV_ALIGN_TOP_LEFT, CASS_X, CASS_Y);
    lv_obj_set_style_bg_color(body, lv_color_hex(CASS_BODY_BG), 0);
    lv_obj_set_style_bg_opa(body, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(body, 3, 0);
    lv_obj_set_style_border_color(body, lv_color_hex(CASS_INK), 0);
    lv_obj_set_style_radius(body, 12, 0);
    lv_obj_set_style_pad_all(body, 0, 0);
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(body, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

    s_sticker = lv_obj_create(body);
    lv_obj_set_size(s_sticker, 240, 24);
    lv_obj_align(s_sticker, LV_ALIGN_TOP_MID, 0, 8);
    lv_obj_set_style_bg_color(s_sticker, lv_color_hex(CASS_STICKER_BG), 0);
    lv_obj_set_style_bg_opa(s_sticker, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_sticker, 2, 0);
    lv_obj_set_style_border_color(s_sticker, lv_color_hex(CASS_INK), 0);
    lv_obj_set_style_radius(s_sticker, 4, 0);
    lv_obj_set_style_pad_all(s_sticker, 0, 0);
    lv_obj_add_flag(s_sticker, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_sticker, on_sticker_click, LV_EVENT_CLICKED, NULL);

    s_sticker_lbl = lv_label_create(s_sticker);
    lv_label_set_text(s_sticker_lbl, "—");
    lv_label_set_long_mode(s_sticker_lbl, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_width(s_sticker_lbl, 230);
    lv_obj_set_style_text_color(s_sticker_lbl, lv_color_hex(CASS_INK), 0);
    lv_obj_center(s_sticker_lbl);
    lv_obj_add_flag(s_sticker_lbl, LV_OBJ_FLAG_EVENT_BUBBLE);

    // Прогресс-бары
    s_bar_block = lv_bar_create(body);
    lv_obj_set_size(s_bar_block, 240, 5);
    lv_obj_align(s_bar_block, LV_ALIGN_TOP_MID, 0, 35);
    lv_bar_set_range(s_bar_block, 0, 100);
    lv_obj_set_style_bg_color(s_bar_block, lv_color_hex(CASS_BAR_BG), 0);
    lv_obj_set_style_bg_color(s_bar_block, lv_color_hex(CASS_BAR_BLOCK), LV_PART_INDICATOR);
    lv_obj_set_style_radius(s_bar_block, 2, 0);
    lv_obj_set_style_radius(s_bar_block, 2, LV_PART_INDICATOR);

    s_bar_total = lv_bar_create(body);
    lv_obj_set_size(s_bar_total, 240, 5);
    lv_obj_align(s_bar_total, LV_ALIGN_TOP_MID, 0, 43);
    lv_bar_set_range(s_bar_total, 0, 100);
    lv_obj_set_style_bg_color(s_bar_total, lv_color_hex(CASS_BAR_BG), 0);
    lv_obj_set_style_bg_color(s_bar_total, lv_color_hex(CASS_BAR_TOTAL), LV_PART_INDICATOR);
    lv_obj_set_style_radius(s_bar_total, 2, 0);
    lv_obj_set_style_radius(s_bar_total, 2, LV_PART_INDICATOR);

    lv_obj_t *window = lv_obj_create(body);
    lv_obj_set_size(window, 52, 22);
    lv_obj_align(window, LV_ALIGN_CENTER, 0, 4);
    lv_obj_set_style_bg_color(window, lv_color_hex(CASS_WINDOW_BG), 0);
    lv_obj_set_style_bg_opa(window, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(window, 2, 0);
    lv_obj_set_style_border_color(window, lv_color_hex(CASS_INK), 0);
    lv_obj_set_style_radius(window, 3, 0);
    lv_obj_set_style_pad_all(window, 0, 0);
    lv_obj_set_scrollbar_mode(window, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(window, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *wound_l = lv_obj_create(window);
    lv_obj_set_size(wound_l, 11, 22);
    lv_obj_align(wound_l, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_set_style_bg_color(wound_l, lv_color_hex(CASS_TAPE_WOUND), 0);
    lv_obj_set_style_bg_opa(wound_l, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(wound_l, 0, 0);
    lv_obj_set_style_radius(wound_l, 0, 0);
    lv_obj_set_style_pad_all(wound_l, 0, 0);

    lv_obj_t *wound_r = lv_obj_create(window);
    lv_obj_set_size(wound_r, 5, 22);
    lv_obj_align(wound_r, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_set_style_bg_color(wound_r, lv_color_hex(CASS_TAPE_WOUND), 0);
    lv_obj_set_style_bg_opa(wound_r, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(wound_r, 0, 0);
    lv_obj_set_style_radius(wound_r, 0, 0);
    lv_obj_set_style_pad_all(wound_r, 0, 0);

    lv_obj_t *span = lv_obj_create(window);
    lv_obj_set_size(span, 32, 3);
    lv_obj_align(span, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(span, lv_color_hex(CASS_TAPE_SPAN), 0);
    lv_obj_set_style_bg_opa(span, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(span, 0, 0);
    lv_obj_set_style_radius(span, 1, 0);
    lv_obj_set_style_pad_all(span, 0, 0);

    lv_obj_t *reel_l = create_reel(body);
    lv_obj_align(reel_l, LV_ALIGN_CENTER, -60, 4);
    s_cross_l = create_cross(reel_l, 34);

    lv_obj_t *reel_r = create_reel(body);
    lv_obj_align(reel_r, LV_ALIGN_CENTER, 60, 4);
    s_cross_r = create_cross(reel_r, 34);

    create_trapezoid_block(body, 130, 144, -40, 8);
    create_hole(body, 10, -48, 64);
    create_hole(body, 10, -16, 58);
    create_hole(body, 10,  16, 58);
    create_hole(body, 10,  48, 64);
    create_screw(body, -125, -60);
    create_screw(body,  125, -60);
    create_screw(body, -125,  60);
    create_screw(body,  125,  60);
    create_screw(body,    0,  44);
}

// ============================================================
// Модалка выбора блока
// ============================================================
static void close_block_modal(void) {
    if (s_modal) { lv_obj_del_async(s_modal); s_modal = NULL; }
}

// Крестик/фон — ОТКАЗ от выбора (не выбрали селект): остаёмся на паузе,
// но помечаем «отклонено», чтобы таймер UI не переоткрыл модалку снова.
static void on_modal_close(lv_event_t *e) {
    tape_status_t st;
    tape_player_get_status(&st);
    if (st.state == TAPE_STATE_PAUSED &&
        st.current_block >= 0 && st.current_block < s_tap_info.count &&
        s_tap_info.blocks[st.current_block].step == TAPE_STEP_SELECT) {
        s_select_dismissed = true;   // не переоткрывать, пока не нажмут PLAY
    }
    close_block_modal();
}

static void on_block_select(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= s_tap_info.count) return;
    
    // Отправляем команду на переход (плеер сам решит, играть или остаться на паузе)
    tape_player_send_cmd(TAPE_CMD_SEEK_BLOCK, NULL, idx);
    close_block_modal();
}

// 0x28: выбран вариант селекта (индекс i). Отправляем плееру TAPE_CMD_SELECT.
static void on_select_choice(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    tape_player_send_cmd(TAPE_CMD_SELECT, NULL, idx);
    close_block_modal();
}

// ------------------------------------------------------------
// Логика управления громкостью
// ------------------------------------------------------------
static void update_volume_icons(void) {
    uint8_t vol = tape_player_get_volume();
    const void *icon_src = &icon_vol_high; // По умолчанию максимум

    if (vol == 0) {
        icon_src = &icon_vol_mute;
    } else if (vol <= 33) {
        icon_src = &icon_vol_low;
    } else if (vol <= 66) {
        icon_src = &icon_vol_med;
    } else {
        icon_src = &icon_vol_high;
    }

    // Обновляем иконку в нижней панели
    if (s_vol_icon_bottom) {
        lv_image_set_src(s_vol_icon_bottom, icon_src);
        // Перекрашиваем в жёлтый
        lv_obj_set_style_image_recolor(s_vol_icon_bottom, lv_color_hex(THEME_COLOR_ICON_ACTIVE), 0);
        lv_obj_set_style_image_recolor_opa(s_vol_icon_bottom, LV_OPA_COVER, 0);
    }
    
    // Обновляем иконку в оверлее
    if (s_vol_icon_modal) {
        lv_image_set_src(s_vol_icon_modal, icon_src);
        lv_obj_set_style_image_recolor(s_vol_icon_modal, lv_color_hex(THEME_COLOR_ICON_ACTIVE), 0);
        lv_obj_set_style_image_recolor_opa(s_vol_icon_modal, LV_OPA_COVER, 0);
    }
}

static void on_volume_changed(lv_event_t *e) {
    lv_obj_t *slider = lv_event_get_target(e);
    int val = lv_slider_get_value(slider);
    
    tape_player_set_volume((uint8_t)val);
    update_volume_icons();
}

// Сохранение громкости в NVS — ТОЛЬКО при отпускании ползунка (не на каждый
// сдвиг!), чтобы не дёргать флеш и не ломать воспроизведение.
static void on_volume_released(lv_event_t *e) {
    (void)e;
    config_save_all();
}

static void on_mute_click(lv_event_t *e) {
    tape_player_toggle_mute(); // Вызываем глобальную функцию
    
    if (s_vol_slider) {
        lv_slider_set_value(s_vol_slider, tape_player_get_volume(), LV_ANIM_OFF);
    }
    update_volume_icons();
}

static void close_vol_modal(lv_event_t *e) {
    if (s_vol_modal) {
        lv_obj_del_async(s_vol_modal);
        s_vol_modal = NULL;
        s_vol_slider = NULL;
        s_vol_icon_modal = NULL;
    }
}

static void on_volume_click(lv_event_t *e) {
    if (s_vol_modal) return;

    // Затемнение фона
    s_vol_modal = lv_obj_create(lv_screen_active());
    lv_obj_set_size(s_vol_modal, 320, 240);
    lv_obj_align(s_vol_modal, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(s_vol_modal, lv_color_hex(THEME_COLOR_SCRIM), 0);
    lv_obj_set_style_bg_opa(s_vol_modal, LV_OPA_60, 0);
    lv_obj_set_style_border_width(s_vol_modal, 0, 0);
    lv_obj_set_style_radius(s_vol_modal, 0, 0);
    lv_obj_set_style_pad_all(s_vol_modal, 0, 0);
    lv_obj_set_scrollbar_mode(s_vol_modal, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(s_vol_modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_vol_modal, close_vol_modal, LV_EVENT_CLICKED, NULL);

    // Панель
    lv_obj_t *panel = lv_obj_create(s_vol_modal);
    lv_obj_set_size(panel, 260, 100);
    lv_obj_align(panel, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(THEME_COLOR_PANEL), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(panel, 2, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(THEME_COLOR_PANEL_BORDER), 0);
    lv_obj_set_style_radius(panel, 6, 0);
    lv_obj_set_style_pad_all(panel, 8, 0);
    lv_obj_add_flag(panel, LV_OBJ_FLAG_CLICKABLE);

    // Заголовок
    lv_obj_t *title = lv_label_create(panel);
    lv_label_set_text(title, "Volume");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(THEME_COLOR_BAR_TEXT), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 0);

    lv_obj_t *btn_close = lv_button_create(panel);
    lv_obj_set_size(btn_close, 24, 24);
    lv_obj_align(btn_close, LV_ALIGN_TOP_RIGHT, 0, -4); // В правом верхнем углу панели
    lv_obj_set_style_bg_color(btn_close, lv_color_hex(THEME_COLOR_DANGER), 0); // Красный
    lv_obj_set_style_bg_opa(btn_close, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(btn_close, 12, 0); // Круглая
    lv_obj_set_style_shadow_width(btn_close, 0, 0);
    lv_obj_set_style_border_width(btn_close, 0, 0);
    // Привязываем тот же callback, что и для закрытия по клику мимо
    lv_obj_add_event_cb(btn_close, close_vol_modal, LV_EVENT_CLICKED, NULL);

    lv_obj_t *lbl_x = lv_label_create(btn_close);
    lv_label_set_text(lbl_x, "X");
    lv_obj_set_style_text_font(lbl_x, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(lbl_x, lv_color_hex(THEME_COLOR_BTN_TEXT), 0);
    lv_obj_center(lbl_x);

    // Иконка Mute (слева в оверлее)
    s_vol_icon_modal = lv_image_create(panel);
    lv_obj_align(s_vol_icon_modal, LV_ALIGN_LEFT_MID, 5, 10);
    lv_obj_add_flag(s_vol_icon_modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_vol_icon_modal, on_mute_click, LV_EVENT_CLICKED, NULL);

    // Ползунок
    s_vol_slider = lv_slider_create(panel);
    lv_obj_set_width(s_vol_slider, 180);
    lv_slider_set_range(s_vol_slider, 0, 100);
    lv_slider_set_value(s_vol_slider, tape_player_get_volume(), LV_ANIM_OFF);
    lv_obj_align(s_vol_slider, LV_ALIGN_RIGHT_MID, -5, 10);
    lv_obj_add_event_cb(s_vol_slider, on_volume_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_vol_slider, on_volume_released, LV_EVENT_RELEASED, NULL);

    update_volume_icons();
}

static void show_block_modal(void) {
    if (s_modal) return;

    s_modal = lv_obj_create(lv_screen_active());
    lv_obj_set_size(s_modal, 320, 240);
    lv_obj_align(s_modal, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(s_modal, lv_color_hex(THEME_COLOR_SCRIM), 0);
    lv_obj_set_style_bg_opa(s_modal, LV_OPA_60, 0);
    lv_obj_set_style_border_width(s_modal, 0, 0);
    lv_obj_set_style_radius(s_modal, 0, 0);
    lv_obj_set_style_pad_all(s_modal, 0, 0);
    lv_obj_set_scrollbar_mode(s_modal, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(s_modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_modal, on_modal_close, LV_EVENT_CLICKED, NULL);

    lv_obj_t *panel = lv_obj_create(s_modal);
    lv_obj_set_size(panel, 280, 200);
    lv_obj_align(panel, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(THEME_COLOR_PANEL), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(panel, 2, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(THEME_COLOR_PANEL_BORDER), 0);
    lv_obj_set_style_radius(panel, 6, 0);
    lv_obj_set_style_pad_all(panel, 4, 0);
    lv_obj_set_scrollbar_mode(panel, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(panel, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *title = lv_label_create(panel);
    lv_label_set_text(title, "Select block:");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(THEME_COLOR_BAR_TEXT), 0);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 4, 4);

    lv_obj_t *btn_close = lv_button_create(panel);
    lv_obj_set_size(btn_close, 24, 24);
    lv_obj_align(btn_close, LV_ALIGN_TOP_RIGHT, -4, 2);
    lv_obj_set_style_bg_color(btn_close, lv_color_hex(THEME_COLOR_DANGER), 0);
    lv_obj_set_style_bg_opa(btn_close, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(btn_close, 12, 0);
    lv_obj_set_style_shadow_width(btn_close, 0, 0);
    lv_obj_set_style_border_width(btn_close, 0, 0);
    lv_obj_add_event_cb(btn_close, on_modal_close, LV_EVENT_CLICKED, NULL);

    lv_obj_t *lbl_x = lv_label_create(btn_close);
    lv_label_set_text(lbl_x, "X");
    lv_obj_set_style_text_font(lbl_x, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(lbl_x, lv_color_hex(THEME_COLOR_BTN_TEXT), 0);
    lv_obj_center(lbl_x);

    lv_obj_t *list = lv_obj_create(panel);
    lv_obj_set_size(list, 260, 155);
    lv_obj_align(list, LV_ALIGN_BOTTOM_MID, 0, -2);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(list, 0, 0);
    lv_obj_set_style_pad_all(list, 2, 0);
    lv_obj_set_style_pad_row(list, 2, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_AUTO);

    // Получаем актуальное состояние плеера для отрисовки
    tape_status_t status;
    tape_player_get_status(&status);

    // Если текущий блок — SELECT (0x28), показываем его СЕЛЕКТЫ (выбор перехода),
    // иначе — обычный список физических блоков.
    const tape_block_t *curb = (status.current_block >= 0 && status.current_block < s_tap_info.count)
                               ? &s_tap_info.blocks[status.current_block] : NULL;
    bool select_mode = (curb && curb->step == TAPE_STEP_SELECT && curb->select_count > 0);

    if (select_mode) {
        lv_label_set_text(title, "Choose to continue:");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    }

    int n_items = select_mode ? curb->select_count : s_tap_info.count;
    for (int i = 0; i < n_items; i++) {
        lv_obj_t *btn = lv_button_create(list);
        lv_obj_set_width(btn, lv_pct(100));
        lv_obj_set_height(btn, 30);
        uint32_t bg = (!select_mode && i == status.current_block) ? THEME_COLOR_LIST_CURRENT : THEME_COLOR_LIST_ITEM;
        lv_obj_set_style_bg_color(btn, lv_color_hex(bg), 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(btn, 4, 0);
        lv_obj_set_style_shadow_width(btn, 0, 0);
        lv_obj_set_style_border_width(btn, 0, 0);
        lv_obj_set_style_pad_all(btn, 4, 0);
        lv_obj_set_style_bg_color(btn, lv_color_hex(THEME_COLOR_LIST_PRESSED), LV_STATE_PRESSED);

        char line[96];
        if (select_mode) {
            const char *nm = curb->select_names + (size_t)i * TAPE_NAME_MAX;
            snprintf(line, sizeof(line), "%s", nm);
            lv_obj_add_event_cb(btn, on_select_choice, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        } else {
            format_block_line(i, false, line, sizeof(line));
            lv_obj_add_event_cb(btn, on_block_select, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        }

        lv_obj_t *lbl = lv_label_create(btn);
        lv_label_set_text(lbl, line);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_SCROLL_CIRCULAR);   // длинные имена — бегущей строкой
        lv_obj_set_width(lbl, 248);   // ширина списка (260) минус паддинги
        lv_obj_set_style_text_color(lbl, lv_color_hex(THEME_COLOR_TEXT), 0);
        lv_obj_align(lbl, LV_ALIGN_LEFT_MID, 4, 0);
    }
}

static void on_sticker_click(lv_event_t *e) {
    if (!s_tap_valid || s_tap_info.count == 0) return;
    tape_player_send_cmd(TAPE_CMD_STOP, NULL, 0);
    show_block_modal();
    tape_player_play_click();
}

static void on_screen_delete(lv_event_t *e) {
    lv_timer_t *t = (lv_timer_t *)lv_event_get_user_data(e);
    if (t) lv_timer_del(t);
}

// ------------------------------------------------------------
// Показ экрана
// ------------------------------------------------------------
void screen_tape_player_show(const char *file_path) {
    // tape_info_t (128..2048 блоков) — в PSRAM (создаём один раз).
    if (!s_tap_info_p) {
        s_tap_info_p = heap_caps_calloc(1, sizeof(tape_info_t), MALLOC_CAP_SPIRAM);
    }
    // Обнуляем указатели (т.к. экран создается заново)
    s_cross_l = NULL;
    s_cross_r = NULL;
    s_sticker = NULL;
    s_sticker_lbl = NULL;
    s_bar_block = NULL;
    s_bar_total = NULL;
    s_modal = NULL;
    s_vol_modal = NULL;
    s_vol_icon_bottom = NULL;
    s_vol_icon_modal = NULL;
    s_vol_slider = NULL;
    s_ui_timer = NULL;
    s_last_ui_block = -1;
    s_select_dismissed = false;

    // 1. Отправляем команду на загрузку файла в задачу-плеер
    if (file_path && file_path[0]) {
        snprintf(s_image_path, sizeof(s_image_path), "%s", file_path);
        s_image_path[sizeof(s_image_path) - 1] = '\0';
        
        // Просим плеер загрузить
        // Просим плеер загрузить
        tape_player_send_cmd(TAPE_CMD_LOAD_FILE, s_image_path, 0);
        s_tap_valid = false; // Пока не знаем, загрузится ли
    }

    // 2. Экран
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(THEME_COLOR_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);

    // 3. Верхняя полоса
    lv_obj_t *top_bar = lv_obj_create(scr);
    lv_obj_set_size(top_bar, 320, 24);
    lv_obj_align(top_bar, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_color(top_bar, lv_color_hex(THEME_COLOR_STATUSBAR), 0);
    lv_obj_set_style_bg_opa(top_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(top_bar, 0, 0);
    lv_obj_set_style_radius(top_bar, 0, 0);
    lv_obj_set_style_pad_all(top_bar, 2, 0);
    lv_obj_set_scrollbar_mode(top_bar, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t *path_lbl = lv_label_create(top_bar);
    lv_label_set_text(path_lbl, s_image_path[0] ? s_image_path : "NO TAPE");
    lv_label_set_long_mode(path_lbl, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_width(path_lbl, 300);
    lv_obj_set_style_text_color(path_lbl, lv_color_hex(THEME_COLOR_PATH), 0);
    lv_obj_align(path_lbl, LV_ALIGN_LEFT_MID, 5, 0);

    // 4. Кнопки управления
    lv_obj_t *ctrl_row = lv_obj_create(scr);
    lv_obj_set_size(ctrl_row, 320, 44);
    lv_obj_align(ctrl_row, LV_ALIGN_BOTTOM_MID, 0, -28);
    lv_obj_set_style_bg_opa(ctrl_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ctrl_row, 0, 0);
    lv_obj_set_style_pad_all(ctrl_row, 0, 0);
    lv_obj_set_style_pad_column(ctrl_row, 2, 0);
    lv_obj_set_flex_flow(ctrl_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(ctrl_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollbar_mode(ctrl_row, LV_SCROLLBAR_MODE_OFF);

    make_ctrl_button(ctrl_row, &icon_btn_prev,  CTRL_ICON_NAV,   on_prev);
    make_ctrl_button(ctrl_row, &icon_btn_play,  CTRL_ICON_PLAY,  on_play);
    make_ctrl_button(ctrl_row, &icon_btn_pause, CTRL_ICON_PAUSE, on_pause);
    make_ctrl_button(ctrl_row, &icon_btn_stop,  CTRL_ICON_STOP,  on_stop);
    make_ctrl_button(ctrl_row, &icon_btn_next,  CTRL_ICON_NAV,   on_next);
    make_ctrl_button(ctrl_row, &icon_btn_rec,   CTRL_ICON_REC,   on_record);

    lv_obj_t *spacer = lv_obj_create(ctrl_row);
    lv_obj_set_size(spacer, 12, 1);
    lv_obj_set_style_bg_opa(spacer, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(spacer, 0, 0);
    lv_obj_set_style_pad_all(spacer, 0, 0);
    make_ctrl_button(ctrl_row, &icon_btn_eject, CTRL_ICON_EJECT, on_eject);

    // 5. Нижняя полоса
    lv_obj_t *status_bar = lv_obj_create(scr);
    lv_obj_set_size(status_bar, 320, 30);
    lv_obj_align(status_bar, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(status_bar, lv_color_hex(THEME_COLOR_STATUSBAR), 0);
    lv_obj_set_style_bg_opa(status_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(status_bar, 0, 0);
    lv_obj_set_style_radius(status_bar, 0, 0);
    lv_obj_set_style_pad_all(status_bar, 2, 0);
    lv_obj_set_scrollbar_mode(status_bar, LV_SCROLLBAR_MODE_OFF);

    // --- Иконка громкости в нижней панели (слева) ---
    s_vol_icon_bottom = lv_image_create(status_bar);
    lv_obj_align(s_vol_icon_bottom, LV_ALIGN_LEFT_MID, 8, 0);
    lv_obj_add_flag(s_vol_icon_bottom, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_vol_icon_bottom, on_volume_click, LV_EVENT_CLICKED, NULL);

    lv_obj_t *btn_back = lv_button_create(status_bar);
    lv_obj_set_size(btn_back, 90, 24);
    lv_obj_align(btn_back, LV_ALIGN_RIGHT_MID, -3, 0);
    lv_obj_set_style_bg_color(btn_back, lv_color_hex(THEME_COLOR_BTN_BG), 0);
    lv_obj_set_style_bg_opa(btn_back, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(btn_back, 4, 0);
    lv_obj_set_style_shadow_width(btn_back, 0, 0);
    lv_obj_set_style_bg_color(btn_back, lv_color_hex(THEME_COLOR_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn_back, on_back, LV_EVENT_CLICKED, NULL);

    lv_obj_t *lbl_back = lv_label_create(btn_back);
    lv_label_set_text(lbl_back, "MENU");
    lv_obj_set_style_text_font(lbl_back, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(lbl_back, lv_color_hex(THEME_COLOR_BTN_TEXT), 0);
    lv_obj_center(lbl_back);

    // 6. Кассета
    create_cassette(scr);

    // 7. Инициализация стикера
    tape_status_t st;
    tape_player_get_status(&st);
    update_block_label(st.ui_block);

    // 8. Запускаем таймер обновления UI
    s_ui_timer = lv_timer_create(ui_update_timer_cb, 50, NULL);
    
    // 9. Обработчик удаления экрана (чтобы убить таймер при выходе)
    lv_obj_add_event_cb(scr, on_screen_delete, LV_EVENT_DELETE, s_ui_timer);

    update_volume_icons();

    ESP_LOGI(TAG, "Player screen shown");
}