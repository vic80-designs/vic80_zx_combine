#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ============================================================
// Конфигурация проекта (хранится в NVS)
// ============================================================

typedef struct {
    uint16_t x_min;
    uint16_t x_max;
    uint16_t y_min;
    uint16_t y_max;
} touch_calib_t;

// Инициализация NVS
void config_init(void);

// --- Калибровка тача ---
bool config_has_touch_calib(void);
bool config_load_touch_calib(touch_calib_t *out);
void config_save_touch_calib(const touch_calib_t *calib);
void config_erase_touch_calib(void);

// --- Общие настройки ---
typedef struct {
    uint8_t volume;
    uint8_t brightness;
    uint32_t pause_ms;
    bool tape_sound;
    bool ui_sound;
    bool zx_border; // <--- ДОБАВЛЕНО
    uint8_t watermark_opa; // Прозрачность watermark в браузере (0..100, 0 = выкл.)
    uint32_t system; // Эмулируемая система (TAPE_SYS_*). Задел (сейчас = ZX).
    uint8_t rotation; // Ориентация дисплея/тача: 0 = базовое положение, 1 = 180° (свободная разводка платы).
} zx_settings_t;

void config_load_settings(zx_settings_t *settings);
void config_save_settings(const zx_settings_t *settings);

// Собрать текущие настройки со всех подсистем и сохранить в NVS.
void config_save_all(void);

#ifdef __cplusplus
}
#endif