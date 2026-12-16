#pragma once

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// ============================================================
// Подсветка дисплея (LEDC → GPIO 7 → база Y1)
// ============================================================

// Инициализация LEDC-канала для подсветки.
// После init — подсветка выключена (0%).
esp_err_t hal_backlight_init(void);

// Установить яркость 0..100 (%).
// 0 — выключено, 100 — максимум.
void hal_backlight_set(uint8_t percent);

// Получить текущую яркость (0..100).
uint8_t hal_backlight_get(void);

#ifdef __cplusplus
}
#endif