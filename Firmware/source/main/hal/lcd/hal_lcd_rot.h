#pragma once

#include <stdint.h>

// ============================================================
// C-совместимый API ориентации дисплея.
// Отдельный заголовок: hal_lcd.h тянет LovyanGFX (C++-only)
// и не может подключаться из .c-файлов (UI, консоль).
// ============================================================

#ifdef __cplusplus
extern "C" {
#endif

// Ориентация дисплея: 0 = 0° (обычная альбомная), 1 = 180° (перевёрнутая).
// Применяется к матрице через LovyanGFX setRotation.
void hal_lcd_set_rotation(uint8_t rot);

// Текущая ориентация (0 или 1)
uint8_t hal_lcd_get_rotation(void);

#ifdef __cplusplus
}
#endif
