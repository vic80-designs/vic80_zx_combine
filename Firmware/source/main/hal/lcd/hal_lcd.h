#pragma once

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

// Инициализация дисплея и SPI-шины
void hal_lcd_init(void);

// Ориентация (0 = 0°, 1 = 180°) — C-совместимый заголовок (для .c-файлов).
#include "hal_lcd_rot.h"

// Доступ к объекту LovyanGFX (для отрисовки)
lgfx::LGFX_Device* hal_lcd_get(void);