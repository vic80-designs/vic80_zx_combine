#include "lv_port_disp.h"
#include "hal_lcd.h"

#include "lvgl.h"
#include "esp_timer.h"
#include "esp_log.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "lv_port_disp";

// Размер буфера — 1/6 экрана (320×40 пикселей)
#define DISP_BUF_LINES  10
#define DISP_HOR_RES    320
#define DISP_VER_RES    240

// Два буфера для двойной буферизации
static lv_color_t s_buf1[DISP_HOR_RES * DISP_BUF_LINES];
static lv_color_t s_buf2[DISP_HOR_RES * DISP_BUF_LINES];

// ------------------------------------------------------------
// Callback: LVGL просит вывести область на экран
// ------------------------------------------------------------
static void disp_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
    lgfx::LGFX_Device *lcd = hal_lcd_get();

    uint32_t w = area->x2 - area->x1 + 1;
    uint32_t h = area->y2 - area->y1 + 1;

    lcd->pushImage(area->x1, area->y1, w, h, (uint16_t *)px_map);
    lcd->waitDMA();
    lv_display_flush_ready(disp);
}

// ------------------------------------------------------------
// Callback тика: LVGL просит миллисекунды
// ------------------------------------------------------------
static uint32_t tick_get_cb(void) {
    return (uint32_t)(esp_timer_get_time() / 1000);
}

// ------------------------------------------------------------
// Инициализация дисплея для LVGL
// ------------------------------------------------------------
void lv_port_disp_init(void) {
    // 1. Создаём дисплей
    lv_display_t *disp = lv_display_create(DISP_HOR_RES, DISP_VER_RES);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565_SWAPPED);

    // 2. Регистрируем буферы
lv_display_set_buffers(disp, s_buf1, NULL,
                       sizeof(s_buf1),
                       LV_DISPLAY_RENDER_MODE_PARTIAL);

    // 3. Callback отрисовки
    lv_display_set_flush_cb(disp, disp_flush);

    // 4. Callback тика
    lv_tick_set_cb(tick_get_cb);

    ESP_LOGI(TAG, "LVGL display initialized (320x240, partial, %d lines)",
             DISP_BUF_LINES);
}

// ------------------------------------------------------------
// Tick — вызывать из цикла (или через lv_timer_handler)
// ------------------------------------------------------------
void lv_port_disp_tick(void) {
    // В v9.6 тик идёт через lv_tick_set_cb, ничего не надо
    // Функция оставлена для совместимости API
}