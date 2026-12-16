#include "hal_touch.h"
#include "hal_lcd.h"
#include "config.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include <math.h>

static const char *TAG = "touch_calib";

// Текущая калибровка (в памяти)
static touch_calib_t s_calib = {};
static bool              s_calib_loaded = false;

// ------------------------------------------------------------
// Точки калибровки (в пикселях): ЛВ, ПВ, ПН, ЛН, Центр
// ------------------------------------------------------------
static const int CALIB_POINTS[5][2] = {
    { 20,  20},   // ЛВ
    {300,  20},   // ПВ
    {300, 220},   // ПН
    { 20, 220},   // ЛН
    {160, 120},   // Центр
};

// ------------------------------------------------------------
// Рисование крестика
// ------------------------------------------------------------
static void draw_crosshair(int x, int y) {
    lgfx::LGFX_Device *lcd = hal_lcd_get();
    if (!lcd) return;
    const int S = 12;
    lcd->drawLine(x - S, y, x + S, y, TFT_YELLOW);
    lcd->drawLine(x, y - S, x, y + S, TFT_YELLOW);
    lcd->drawPixel(x, y, TFT_WHITE);
}

// ------------------------------------------------------------
// Ожидание стабильного касания (σ ≤ 60 по обеим осям)
// ------------------------------------------------------------
static bool wait_stable_touch(uint16_t *out_x, uint16_t *out_y) {
    uint16_t rx, ry;
    TickType_t start = xTaskGetTickCount();

    // 1. Ждём первое касание (таймаут 30 сек)
    while (!hal_touch_read_raw(&rx, &ry)) {
        vTaskDelay(pdMS_TO_TICKS(20));
        if ((xTaskGetTickCount() - start) > pdMS_TO_TICKS(30000)) {
            ESP_LOGE(TAG, "timeout waiting for touch");
            return false;
        }
    }

    // 2. Пауза на стабилизацию руки
    vTaskDelay(pdMS_TO_TICKS(100));

    // 3. Собираем 16 замеров
    const int N = 16;
    uint32_t sx[16], sy[16];
    int got = 0;
    for (int i = 0; i < N; i++) {
        if (hal_touch_read_raw(&rx, &ry)) {
            sx[got] = rx;
            sy[got] = ry;
            got++;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }

    if (got < 8) {
        ESP_LOGW(TAG, "too few samples (%d)", got);
        return false;
    }

    // 4. Среднее
    uint32_t mx = 0, my = 0;
    for (int i = 0; i < got; i++) { mx += sx[i]; my += sy[i]; }
    mx /= got; my /= got;

    // 5. Стандартное отклонение
    uint64_t vx = 0, vy = 0;
    for (int i = 0; i < got; i++) {
        int dx = (int)sx[i] - (int)mx;
        int dy = (int)sy[i] - (int)my;
        vx += (uint64_t)(dx * dx);
        vy += (uint64_t)(dy * dy);
    }
    int sigx = (int)sqrt((double)vx / got);
    int sigy = (int)sqrt((double)vy / got);

    ESP_LOGI(TAG, "mean=(%lu,%lu) σ=(%d,%d) n=%d",
             (unsigned long)mx, (unsigned long)my, sigx, sigy, got);

    if (sigx > 60 || sigy > 60) {
        ESP_LOGW(TAG, "too noisy, retry");
        return false;
    }

    *out_x = mx;
    *out_y = my;
    return true;
}

// ------------------------------------------------------------
// Ожидание отпускания
// ------------------------------------------------------------
static void wait_release(void) {
    uint16_t rx, ry;
    while (hal_touch_read_raw(&rx, &ry)) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

// ------------------------------------------------------------
// Основная процедура калибровки
// ------------------------------------------------------------
bool hal_touch_run_calibration(void) {
    lgfx::LGFX_Device *lcd = hal_lcd_get();
    if (!lcd) return false;

    // Приветственный экран
    lcd->fillScreen(TFT_BLACK);
    lcd->setTextColor(TFT_WHITE, TFT_BLACK);
    lcd->drawString("Touch calibration", 20, 60, 4);
    lcd->drawString("Use stylus.", 20, 100, 2);
    lcd->drawString("Tap center of each crosshair.", 20, 120, 2);
    vTaskDelay(pdMS_TO_TICKS(3000));

    uint16_t raw_x[5], raw_y[5];

    for (int i = 0; i < 5; i++) {
        int px = CALIB_POINTS[i][0];
        int py = CALIB_POINTS[i][1];
        bool ok = false;

        for (int attempt = 0; attempt < 3 && !ok; attempt++) {
            lcd->fillScreen(TFT_BLACK);

            // Индикатор прогресса
            char info[32];
            snprintf(info, sizeof(info), "%d/5", i + 1);
            lcd->setTextColor(TFT_DARKGREY, TFT_BLACK);
            lcd->drawString(info, 285, 5, 2);

            draw_crosshair(px, py);

            ok = wait_stable_touch(&raw_x[i], &raw_y[i]);
            if (!ok) {
                lcd->fillScreen(TFT_BLACK);
                lcd->setTextColor(TFT_RED, TFT_BLACK);
                lcd->drawString("Too noisy. Try again.", 40, 110, 2);
                vTaskDelay(pdMS_TO_TICKS(1200));
            }
        }

        if (!ok) {
            ESP_LOGE(TAG, "calibration failed at point %d", i);
            lcd->fillScreen(TFT_BLACK);
            lcd->setTextColor(TFT_RED, TFT_BLACK);
            lcd->drawString("Calibration failed", 40, 110, 2);
            vTaskDelay(pdMS_TO_TICKS(2000));
            return false;
        }

        wait_release();
    }

    // --- Вычисление калибровки ---
    // X_min = среднее по левым точкам (индексы 0 и 3)
    // X_max = среднее по правым точкам (1 и 2)
    // Y_min = среднее по верхним точкам (0 и 1)
    // Y_max = среднее по нижним точкам (2 и 3)
    touch_calib_t c;
    c.x_min = (raw_x[0] + raw_x[3]) / 2;
    c.x_max = (raw_x[1] + raw_x[2]) / 2;
    c.y_min = (raw_y[0] + raw_y[1]) / 2;
    c.y_max = (raw_y[2] + raw_y[3]) / 2;

    ESP_LOGI(TAG, "raw points:");
    ESP_LOGI(TAG, "  TL=(%u,%u) TR=(%u,%u)", raw_x[0], raw_y[0], raw_x[1], raw_y[1]);
    ESP_LOGI(TAG, "  BR=(%u,%u) BL=(%u,%u)", raw_x[2], raw_y[2], raw_x[3], raw_y[3]);
    ESP_LOGI(TAG, "  C =(%u,%u)", raw_x[4], raw_y[4]);
    ESP_LOGI(TAG, "calib: X[%u..%u] Y[%u..%u]", c.x_min, c.x_max, c.y_min, c.y_max);

    // --- Проверка "здравого смысла": центр ---
    int cx = 20 + ((int)raw_x[4] - (int)c.x_min) * 280 / ((int)c.x_max - (int)c.x_min);
    int cy = 20 + ((int)raw_y[4] - (int)c.y_min) * 200 / ((int)c.y_max - (int)c.y_min);
    ESP_LOGI(TAG, "center check: computed (%d,%d), expected (160,120)", cx, cy);

    if (cx < 140 || cx > 180 || cy < 100 || cy > 140) {
        ESP_LOGE(TAG, "center check failed");
        lcd->fillScreen(TFT_BLACK);
        lcd->setTextColor(TFT_RED, TFT_BLACK);
        lcd->drawString("Center check failed", 30, 100, 2);
        lcd->drawString("Try again with stylus", 30, 130, 2);
        vTaskDelay(pdMS_TO_TICKS(3000));
        return false;
    }

    // --- Сохраняем ---
    s_calib = c;
    s_calib_loaded = true;
    config_save_touch_calib(&c);

    lcd->fillScreen(TFT_BLACK);
    lcd->setTextColor(TFT_GREEN, TFT_BLACK);
    lcd->drawString("Calibration OK!", 40, 110, 2);
    vTaskDelay(pdMS_TO_TICKS(2000));

    return true;
}

// ------------------------------------------------------------
// Загрузка калибровки из NVS
// ------------------------------------------------------------
bool hal_touch_load_calibration(void) {
    if (config_load_touch_calib(&s_calib)) {
        s_calib_loaded = true;
        return true;
    }
    s_calib_loaded = false;
    return false;
}

// ------------------------------------------------------------
// Сохранение калибровки
// ------------------------------------------------------------
void hal_touch_save_calibration(const touch_calib_t *calib) {
    if (!calib) return;
    s_calib = *calib;
    s_calib_loaded = true;
    config_save_touch_calib(calib);
}

// ------------------------------------------------------------
// Чтение в пикселях
// ------------------------------------------------------------
bool hal_touch_read_pixels(uint16_t *x, uint16_t *y) {
    if (!s_calib_loaded) return false;

    uint16_t rx, ry;
    if (!hal_touch_read_raw(&rx, &ry)) return false;

    // Калибровочные точки: X: 20..300, Y: 20..220
    int px = 20 + ((int)rx - (int)s_calib.x_min) * (300 - 20) / ((int)s_calib.x_max - (int)s_calib.x_min);
    int py = 20 + ((int)ry - (int)s_calib.y_min) * (220 - 20) / ((int)s_calib.y_max - (int)s_calib.y_min);

    if (px < 0)   px = 0;
    if (px > 319) px = 319;
    if (py < 0)   py = 0;
    if (py > 239) py = 239;

    *x = (uint16_t)px;
    *y = (uint16_t)py;
    return true;
}