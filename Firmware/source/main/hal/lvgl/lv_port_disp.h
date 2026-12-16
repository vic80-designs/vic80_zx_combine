#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Инициализация LVGL-дисплея
void lv_port_disp_init(void);

// Передать управление LVGL (вызывать из цикла)
void lv_port_disp_tick(void);

#ifdef __cplusplus
}
#endif