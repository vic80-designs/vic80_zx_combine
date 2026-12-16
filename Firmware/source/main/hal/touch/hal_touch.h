#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "config.h"   // ← для touch_calib_t

#ifdef __cplusplus
extern "C" {
#endif

// ============================================================
// HAL для тача XPT2046
// ============================================================

// Инициализация SPI-шины и контроллера
void hal_touch_init(void);

// Чтение сырых значений (0..4095)
bool hal_touch_read_raw(uint16_t *x, uint16_t *y);

// Поправка разворота тач-панели на 180° (согласовано с hal_lcd_set_rotation).
// rot = 0 — обычная ориентация, rot = 1 — перевёрнутая (инверсия X/Y + swap).
void hal_touch_set_flip(uint8_t rot);

// --- Калибровка ---

// Загрузить калибровку из NVS. true — если есть валидная.
bool hal_touch_load_calibration(void);

// Сохранить калибровку в NVS (и применить её в памяти)
void hal_touch_save_calibration(const touch_calib_t *calib);

// Запустить процедуру калибровки (5 точек, интерактивно).
bool hal_touch_run_calibration(void);

// Чтение с пересчётом в пиксели (0..319, 0..239).
bool hal_touch_read_pixels(uint16_t *x, uint16_t *y);

#ifdef __cplusplus
}
#endif