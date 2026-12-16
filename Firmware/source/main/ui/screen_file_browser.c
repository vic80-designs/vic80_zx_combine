#include "lvgl.h"

#include "screen_file_browser.h"
#include "screen_viewer.h"
#include "ui.h"
#include "ui_widgets.h"
#include "hal_storage.h"
#include "theme.h"
#include "icons.h"
#include "screen_tape_player.h"
#include "tape_player.h"
#include "screen_txt_viewer.h"

#include "esp_log.h"

#include <string.h>
#include <stdio.h>
#include <inttypes.h>

static const char *TAG = "browser";

#define MAX_ENTRIES         64
#define MAX_PATH_SEGMENTS   16

static hal_storage_entry_t s_entries[MAX_ENTRIES];
static char                s_current_path[256] = HAL_STORAGE_MOUNT_POINT;
static browser_context_t   s_context = BROWSER_CTX_TAPE;

typedef struct {
    char name[64];
    char path[256];
} path_segment_t;

static path_segment_t s_segments[MAX_PATH_SEGMENTS];
static int            s_segment_count = 0;

static void path_go_up(char *path) {
    if (strcmp(path, HAL_STORAGE_MOUNT_POINT) == 0) return;
    char *last = strrchr(path, '/');
    if (last != NULL && last != path) *last = '\0';
}

static void path_append(char *path, const char *name, size_t size) {
    size_t len = strlen(path);
    if (len + 1 + strlen(name) < size) {
        path[len] = '/';
        strcpy(path + len + 1, name);
    }
}

static void path_split(const char *path) {
    s_segment_count = 0;
    if (!path || path[0] != '/') return;

    char buf[256];
    strncpy(buf, path, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';

    char accumulated[256] = "";
    char *token = strtok(buf, "/");

    while (token && s_segment_count < MAX_PATH_SEGMENTS) {
        size_t alen = strlen(accumulated);
        if (alen + 1 + strlen(token) < sizeof(accumulated)) {
            accumulated[alen] = '/';
            strcpy(accumulated + alen + 1, token);
        }

        size_t name_len = strlen(token);
        if (name_len >= sizeof(s_segments[s_segment_count].name)) name_len = sizeof(s_segments[s_segment_count].name) - 1;
        memcpy(s_segments[s_segment_count].name, token, name_len);
        s_segments[s_segment_count].name[name_len] = '\0';

        size_t path_len = strlen(accumulated);
        if (path_len >= sizeof(s_segments[s_segment_count].path)) path_len = sizeof(s_segments[s_segment_count].path) - 1;
        memcpy(s_segments[s_segment_count].path, accumulated, path_len);
        s_segments[s_segment_count].path[path_len] = '\0';

        s_segment_count++;
        token = strtok(NULL, "/");
    }
    if (s_segment_count > 4) {
        path_segment_t temp[MAX_PATH_SEGMENTS];
        temp[0] = s_segments[0];
        strcpy(temp[1].name, "...");
        temp[1].path[0] = '\0';
        temp[2] = s_segments[s_segment_count - 2];
        temp[3] = s_segments[s_segment_count - 1];
        for (int i = 0; i < 4; i++) s_segments[i] = temp[i];
        s_segment_count = 4;
    }
}

// (strip_theme_style → ui_strip_style из ui_widgets, №2)

// --- Фильтрация по контексту ---
static bool is_entry_supported(const hal_storage_entry_t *e) {
    if (e->is_dir) return true;
    const char *ext = strrchr(e->name, '.');
    if (!ext) return false;
    ext++;
    
    switch (s_context) {
        case BROWSER_CTX_TAPE:
            return (strcasecmp(ext, "tap") == 0 || strcasecmp(ext, "tzx") == 0);
        case BROWSER_CTX_DISK:
            return (strcasecmp(ext, "trd") == 0 || strcasecmp(ext, "scl") == 0 || strcasecmp(ext, "fdi") == 0);
        case BROWSER_CTX_VIEWER:
            return (strcasecmp(ext, "scr") == 0 || strcasecmp(ext, "txt") == 0 || strcasecmp(ext, "bmp") == 0);
        case BROWSER_CTX_SYSTEM:
        default:
            return true;
    }
}

static void on_back(lv_event_t *e) {
    (void)e;
    tape_player_play_click();

    if (strcmp(s_current_path, HAL_STORAGE_MOUNT_POINT) == 0) {
        // Если мы в корне — возвращаемся туда, откуда пришли
        if (s_context == BROWSER_CTX_TAPE) {
            ESP_LOGI(TAG, "Exit to tape player");
            ui_show_tape_player(NULL);
        } else if (s_context == BROWSER_CTX_VIEWER) {
            ESP_LOGI(TAG, "Exit to main menu");
            ui_show_main_menu(); // <--- НОВОЕ: Возврат в меню
        } else {
            // На будущее (Disk Drive) или другие контексты
            ESP_LOGI(TAG, "Exit to main menu (default)");
            ui_show_main_menu();
        }
        return;
    }

    // Если мы не в корне — просто поднимаемся на уровень выше
    path_go_up(s_current_path);
    ESP_LOGI(TAG, "Up to: %s", s_current_path);

    screen_file_browser_show(s_context); // <--- Передаем контекст, чтобы фильтрация не сбилась
}

static void on_crumb_click(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= s_segment_count) return;
    strncpy(s_current_path, s_segments[idx].path, sizeof(s_current_path) - 1);
    s_current_path[sizeof(s_current_path) - 1] = '\0';
    ESP_LOGI(TAG, "Crumb jump to: %s", s_current_path);

    tape_player_play_click();
    screen_file_browser_show(s_context); // Передаем контекст
}

static lv_color_t color_for_entry(const hal_storage_entry_t *e) {
    if (e->is_dir) return lv_color_hex(BROWSER_TINT_FOLDER);
    const char *ext = strrchr(e->name, '.');
    if (!ext) return lv_color_hex(THEME_COLOR_NEUTRAL);
    ext++;
    if (strcasecmp(ext, "tap") == 0) return lv_color_hex(BROWSER_TINT_TAP);
    if (strcasecmp(ext, "tzx") == 0) return lv_color_hex(BROWSER_TINT_TZX);
    if (strcasecmp(ext, "trd") == 0) return lv_color_hex(BROWSER_TINT_TRD);
    if (strcasecmp(ext, "scl") == 0) return lv_color_hex(BROWSER_TINT_SCL);
    if (strcasecmp(ext, "fdi") == 0) return lv_color_hex(BROWSER_TINT_FDI);
    if (strcasecmp(ext, "zip") == 0) return lv_color_hex(BROWSER_TINT_ZIP);
    return lv_color_hex(THEME_COLOR_NEUTRAL);
}

static void on_entry_click(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= MAX_ENTRIES) return;

    hal_storage_entry_t *entry = &s_entries[idx];

    // Защита от клика по неподдерживаемому файлу
    if (!is_entry_supported(entry)) return;

    tape_player_play_click();

    if (entry->is_dir) {
        path_append(s_current_path, entry->name, sizeof(s_current_path));
        ESP_LOGI(TAG, "Enter: %s", s_current_path);
        screen_file_browser_show(s_context);
    } else {
        ESP_LOGI(TAG, "Selected file: %s (%u bytes)", entry->name, (unsigned)entry->size);
        
        // 1. Формируем полный путь (инициализируем нулями на всякий случай)
        char full_path[512] = {0}; 
        size_t plen = strlen(s_current_path);
        size_t nlen = strlen(entry->name);

        if (plen + 1 + nlen < sizeof(full_path)) {
            memcpy(full_path, s_current_path, plen);
            full_path[plen] = '/';
            memcpy(full_path + plen + 1, entry->name, nlen);
            full_path[plen + 1 + nlen] = '\0';
        } else {
            ESP_LOGE(TAG, "Path too long!");
            return;
        }

        // 2. Проверяем расширение БЕЗОПАСНО (сначала проверяем на NULL)
        const char *ext = strrchr(entry->name, '.');
        if (ext != NULL) {
            if (strcasecmp(ext, ".tap") == 0 || strcasecmp(ext, ".tzx") == 0) {
                ui_set_last_browser_path(s_current_path);
                ESP_LOGI(TAG, "Opening tape player: %s", full_path);
                screen_tape_player_show(full_path);
            } 
            else if (strcasecmp(ext, ".scr") == 0) {
                ui_set_last_browser_path(s_current_path);
                ESP_LOGI(TAG, "Opening SCR viewer: %s", full_path);
                screen_viewer_show(full_path);
            } 
            else if (strcasecmp(ext, ".txt") == 0) {
                ui_set_last_browser_path(s_current_path);
                ESP_LOGI(TAG, "Opening TXT viewer: %s", full_path);
                screen_txt_viewer_show(full_path);
            }
        } else {
            ESP_LOGW(TAG, "File has no extension: %s", entry->name);
        }
    }
}

// Надпись-контекст для watermark (откуда открыт браузер).
static const char* browser_context_label(browser_context_t ctx) {
    switch (ctx) {
        case BROWSER_CTX_TAPE:   return "TAPE PLAYER";
        case BROWSER_CTX_DISK:   return "DISK DRIVE";
        case BROWSER_CTX_VIEWER: return "VIEWER";
        case BROWSER_CTX_SYSTEM:
        default:                 return "FILES";
    }
}

void screen_file_browser_show(browser_context_t ctx) {
    s_context = ctx;
    int n = hal_storage_list(s_current_path, s_entries, MAX_ENTRIES);
    if (n < 0) n = 0;
    ESP_LOGI(TAG, "Listing %s — %d entries (ctx=%d)", s_current_path, n, ctx);

    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(THEME_COLOR_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);

    lv_obj_t *top_bar = lv_obj_create(scr);
    lv_obj_set_size(top_bar, 320, 24);
    lv_obj_align(top_bar, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_color(top_bar, lv_color_hex(THEME_COLOR_STATUSBAR), 0);
    lv_obj_set_style_bg_opa(top_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(top_bar, 0, 0);
    lv_obj_set_style_radius(top_bar, 0, 0);
    lv_obj_set_style_pad_all(top_bar, 2, 0);
    lv_obj_set_style_pad_column(top_bar, 4, 0);
    lv_obj_set_flex_flow(top_bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top_bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollbar_mode(top_bar, LV_SCROLLBAR_MODE_OFF);

    path_split(s_current_path);

    for (int i = 0; i < s_segment_count; i++) {
        bool is_last = (i == s_segment_count - 1);
        bool is_marker = (strcmp(s_segments[i].name, "...") == 0);
        lv_obj_t *lbl = lv_label_create(top_bar);
        lv_label_set_text(lbl, s_segments[i].name);
        if (is_last) lv_obj_set_style_text_color(lbl, lv_color_hex(THEME_COLOR_TEXT), 0);
        else if (is_marker) lv_obj_set_style_text_color(lbl, lv_color_hex(THEME_COLOR_MUTED), 0);
        else {
            lv_obj_set_style_text_color(lbl, lv_color_hex(THEME_COLOR_PATH), 0);
            lv_obj_add_flag(lbl, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(lbl, on_crumb_click, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        }
        if (!is_last) {
            lv_obj_t *sep = lv_label_create(top_bar);
            lv_label_set_text(sep, ">");
            lv_obj_set_style_text_color(sep, lv_color_hex(THEME_COLOR_MUTED), 0);
        }
    }

    lv_obj_t *list = lv_obj_create(scr);
    lv_obj_set_size(list, 310, 172);
    lv_obj_align(list, LV_ALIGN_TOP_MID, 0, 26);
    ui_strip_style(list);
    lv_obj_set_style_pad_all(list, 2, 0);
    lv_obj_set_style_pad_row(list, 2, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

    if (n == 0) {
        lv_obj_t *empty = lv_label_create(scr);
        lv_label_set_text(empty, "(empty)");
        lv_obj_set_style_text_color(empty, lv_color_hex(THEME_COLOR_MUTED), 0);
        lv_obj_align(empty, LV_ALIGN_CENTER, 0, 0);
    } else {
        bool at_root = (strcmp(s_current_path, HAL_STORAGE_MOUNT_POINT) == 0);
        if (!at_root) {
            lv_obj_t *btn_up = lv_button_create(list);
            lv_obj_set_width(btn_up, lv_pct(100));
            lv_obj_set_height(btn_up, 30);
            ui_strip_style(btn_up);
            lv_obj_set_style_radius(btn_up, 2, 0);
            lv_obj_set_style_pad_all(btn_up, 4, 0);
            lv_obj_set_style_bg_opa(btn_up, LV_OPA_50, LV_STATE_PRESSED);
            lv_obj_set_style_bg_color(btn_up, lv_color_hex(THEME_COLOR_PRESSED), LV_STATE_PRESSED);
            lv_obj_add_event_cb(btn_up, on_back, LV_EVENT_CLICKED, NULL);
            lv_obj_t *lbl_up = lv_label_create(btn_up);
            lv_label_set_text(lbl_up, "..");
            lv_obj_set_style_text_color(lbl_up, lv_color_hex(THEME_COLOR_PATH), 0);
            lv_obj_align(lbl_up, LV_ALIGN_LEFT_MID, 4, 0);
        }

        for (int i = 0; i < n; i++) {
            bool supported = is_entry_supported(&s_entries[i]);

            lv_obj_t *btn = lv_button_create(list);
            lv_obj_set_width(btn, lv_pct(100));
            lv_obj_set_height(btn, 28);
            ui_strip_style(btn);
            lv_obj_set_style_radius(btn, 2, 0);
            lv_obj_set_style_pad_all(btn, 2, 0);

            if (supported) {
                lv_obj_set_style_bg_opa(btn, LV_OPA_50, LV_STATE_PRESSED);
                lv_obj_set_style_bg_color(btn, lv_color_hex(THEME_COLOR_PRESSED), LV_STATE_PRESSED);
                lv_obj_add_event_cb(btn, on_entry_click, LV_EVENT_CLICKED, (void *)(intptr_t)i);
            } else {
                // Делаем кнопку некликабельной, без эффекта нажатия
                lv_obj_remove_flag(btn, LV_OBJ_FLAG_CLICKABLE);
            }

            const void *icon_src = &icon_file;
            if (s_entries[i].is_dir) {
                icon_src = &icon_folder;
            } else {
                const char *ext = strrchr(s_entries[i].name, '.');
                if (ext) {
                    ext++;
                    if (strcasecmp(ext, "tap") == 0 || strcasecmp(ext, "tzx") == 0) icon_src = &icon_tape;
                    else if (strcasecmp(ext, "trd") == 0 || strcasecmp(ext, "scl") == 0 || strcasecmp(ext, "fdi") == 0) icon_src = &icon_disk;
                    else if (strcasecmp(ext, "zip") == 0) icon_src = &icon_zip;
                }
            }

            lv_obj_t *img = lv_image_create(btn);
            lv_image_set_src(img, icon_src);
            
            if (supported) {
                lv_obj_set_style_image_recolor(img, color_for_entry(&s_entries[i]), 0);
                lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
            } else {
                lv_obj_set_style_image_recolor(img, lv_color_hex(THEME_COLOR_DISABLED), 0);
                lv_obj_set_style_image_recolor_opa(img, LV_OPA_40, 0);
            }
            lv_obj_align(img, LV_ALIGN_LEFT_MID, 2, 0);

            lv_obj_t *lbl = lv_label_create(btn);
            lv_label_set_long_mode(lbl, LV_LABEL_LONG_SCROLL_CIRCULAR);
            lv_obj_set_width(lbl, 260);
            if (supported) {
                lv_obj_set_style_text_color(lbl, lv_color_hex(THEME_COLOR_TEXT), 0);
            } else {
                lv_obj_set_style_text_color(lbl, lv_color_hex(THEME_COLOR_DISABLED), 0);
            }
            lv_label_set_text(lbl, s_entries[i].name);
            lv_obj_align(lbl, LV_ALIGN_LEFT_MID, 28, 0);
        }
    }

    lv_obj_t *status_bar = lv_obj_create(scr);
    lv_obj_set_size(status_bar, 320, 30);
    lv_obj_align(status_bar, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(status_bar, lv_color_hex(THEME_COLOR_STATUSBAR), 0);
    lv_obj_set_style_bg_opa(status_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(status_bar, 0, 0);
    lv_obj_set_style_radius(status_bar, 0, 0);
    lv_obj_set_style_pad_all(status_bar, 2, 0);
    lv_obj_set_scrollbar_mode(status_bar, LV_SCROLLBAR_MODE_OFF);

    char sd_text[64];
    char label[16] = "SD";
    hal_storage_get_volume_label(label, sizeof(label));
    uint64_t total = 0, free_b = 0;
    if (hal_storage_get_info(&total, &free_b)) {
        snprintf(sd_text, sizeof(sd_text), "%s  %" PRIu64 " MB", label, free_b / (1024 * 1024));
    } else {
        snprintf(sd_text, sizeof(sd_text), "%s", label);
    }
    lv_obj_t *sd_lbl = lv_label_create(status_bar);
    lv_label_set_text(sd_lbl, sd_text);
    lv_obj_set_style_text_color(sd_lbl, lv_color_hex(THEME_COLOR_BAR_TEXT), 0);
    lv_obj_align(sd_lbl, LV_ALIGN_LEFT_MID, 5, 0);

    lv_obj_t *btn_back = lv_button_create(status_bar);
    lv_obj_set_size(btn_back, 90, 24);
    lv_obj_align(btn_back, LV_ALIGN_RIGHT_MID, -3, 0);
    ui_strip_style(btn_back);
    lv_obj_set_style_radius(btn_back, 4, 0);
    lv_obj_set_style_bg_opa(btn_back, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn_back, lv_color_hex(THEME_COLOR_BTN_BG), 0);
    lv_obj_set_style_bg_color(btn_back, lv_color_hex(THEME_COLOR_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn_back, on_back, LV_EVENT_CLICKED, NULL);

    lv_obj_t *lbl_back = lv_label_create(btn_back);
    lv_label_set_text(lbl_back, "< Back");
    lv_obj_set_style_text_color(lbl_back, lv_color_hex(THEME_COLOR_BTN_TEXT), 0);
    lv_obj_center(lbl_back);

    // ===== Watermark: контекст браузера (прозрачность настраивается в Display Settings) =====
    // Примечание: использует montserrat_24 (латиница, крупный) — это осознанно
    // для крупной надписи; НЕ путать с рудиментом шрифтов (см. HANDOFF, чистка мусора).
    uint8_t wm_pct = tape_player_get_watermark_opa(); // 0..100 %
    if (wm_pct > 0) {
        lv_obj_t *wm = lv_label_create(scr);
        lv_label_set_text(wm, browser_context_label(ctx));
        lv_obj_set_style_text_font(wm, &lv_font_montserrat_40, 0);
        lv_obj_set_style_text_color(wm, lv_color_hex(THEME_COLOR_NEUTRAL), 0);
        lv_obj_set_style_text_opa(wm, (lv_opa_t)(wm_pct * 255 / 100), 0);
        lv_obj_align(wm, LV_ALIGN_TOP_MID, 0, 90); // в области списка, не поверх полос
        lv_obj_remove_flag(wm, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(wm, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scrollbar_mode(wm, LV_SCROLLBAR_MODE_OFF);
    }

    ESP_LOGI(TAG, "Browser screen shown");
}