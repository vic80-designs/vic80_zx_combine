#include "screen_viewer.h"
#include "ui.h"
#include "theme.h"
#include "scr_parser.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include <string.h>
#include "esp_random.h"
#include "tape_player.h"

static const char *TAG = "viewer";

static lv_obj_t *s_canvas = NULL;
static uint16_t *s_img_buf = NULL;

// Освобождение буфера строго в момент удаления экрана просмотрщика.
// Это устраняет гонку: раньше s_img_buf освобождался по тапу ДО того, как
// старый экран (с lv_canvas, ссылающимся на буфер) фактически удалялся
// асинхронно (lv_obj_del_async) — LVGL мог отрисовать canvas по уже
// освобождённой PSRAM → StoreProhibited → перезагрузка контроллера.
static void viewer_release_buffer(void) {
    if (s_img_buf) {
        heap_caps_free(s_img_buf);
        s_img_buf = NULL;
    }
    s_canvas = NULL;
}

static void on_screen_delete(lv_event_t *e) {
    (void)e;
    viewer_release_buffer();
}

static void on_viewer_tap(lv_event_t *e) {
    // Просто переходим в браузер. Память освободит LV_EVENT_DELETE
    // удаляемого экрана (on_screen_delete) — когда canvas гарантированно
    // больше не рисуется.
    ESP_LOGI(TAG, "Exit viewer");
    ui_show_file_browser(BROWSER_CTX_VIEWER);
}

void screen_viewer_show(const char *path) {
    // 1. Выделяем свежий буфер под картинку (256 * 192 = 49152 пикселей)
    // 49152 * 2 байта = ~96 КБ (идеально для PSRAM).
    // Владелец буфера — экран просмотрщика (освобождение по LV_EVENT_DELETE).
    // Если буфер остался с прошлого раза (нештатный заход без удаления экрана)
    // — подчищаем, чтобы не плодить утечку.
    if (s_img_buf) {
        viewer_release_buffer();
    }
    s_img_buf = heap_caps_malloc(256 * 192 * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    if (!s_img_buf) {
        ESP_LOGE(TAG, "Failed to allocate image buffer!");
        return;
    }

    // 2. Парсим файл
    if (!scr_parse_to_buffer(path, s_img_buf)) {
        ESP_LOGE(TAG, "Failed to parse .scr file: %s", path);
        viewer_release_buffer();
        return;
    }

        // 3. Создаем экран
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(VIEWER_BG), 0); // Фон просмотрщика .scr
    lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);
    
    // Обработчик тапа по экрану для выхода
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, on_viewer_tap, LV_EVENT_CLICKED, NULL);

    int pattern_idx = 0;
    // === Рисуем случайный полосатый фон (живая имитация ленты) ===
    if (tape_player_get_zx_border()) {
        int current_y = 0;

        while (current_y < 240) {
            // Генерируем случайную высоту от 4 до 11 пикселей
            // esp_random() % 8 дает 0..7, прибавляем 4, получаем 4..11
            int h = (esp_random() % 8) + 4; 
            
            if (current_y + h > 240) {
                h = 240 - current_y; // Обрезаем последнюю полосу
            }

            lv_obj_t *stripe = lv_obj_create(scr);
            lv_obj_set_size(stripe, 320, h);
            lv_obj_set_pos(stripe, 0, current_y);
            
            // Жестко убираем всю тему и оформление
            lv_obj_set_style_border_width(stripe, 0, 0);
            lv_obj_set_style_radius(stripe, 0, 0);
            lv_obj_set_style_pad_all(stripe, 0, 0);
            
            // УБИРАЕМ СКРОЛЛБАР (те самые нолики)
            lv_obj_set_scrollbar_mode(stripe, LV_SCROLLBAR_MODE_OFF);
            lv_obj_remove_flag(stripe, LV_OBJ_FLAG_SCROLLABLE);
            
            // Отключаем кликабельность, чтобы тап проходил на экран
            lv_obj_remove_flag(stripe, LV_OBJ_FLAG_CLICKABLE);

            // Чередуем цвета: 0 - синий, 1 - желтый
            uint32_t color = (pattern_idx % 2 == 0) ? VIEWER_BORDER_BLUE : VIEWER_BORDER_YELLOW;
            lv_obj_set_style_bg_color(stripe, lv_color_hex(color), 0);
            
            current_y += h;
            pattern_idx++;
        }
    }
    // ========================================================

    // 4. Рисуем на Canvas
    s_canvas = lv_canvas_create(scr);
    lv_canvas_set_buffer(s_canvas, s_img_buf, 256, 192, LV_COLOR_FORMAT_RGB565);
    
    // Выравниваем по центру (320-256)/2 = 32, (240-192)/2 = 24
    lv_obj_align(s_canvas, LV_ALIGN_CENTER, 0, 0);

    // Освобождаем буфер в момент удаления экрана (паттерн screen_txt_viewer.c):
    // canvas к этому моменту уже не рисуется → безопасно.
    lv_obj_add_event_cb(scr, on_screen_delete, LV_EVENT_DELETE, NULL);

    ESP_LOGI(TAG, "Viewer shown: %s", path);
}