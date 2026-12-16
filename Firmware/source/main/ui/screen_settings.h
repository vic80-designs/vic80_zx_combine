#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void screen_settings_show(void);
void screen_settings_show_video(void);
void screen_settings_show_audio(void);
void screen_settings_show_tape(void);   // <--- НОВОЕ
void screen_settings_show_calibration(void);
void screen_settings_show_rotate(void);   // <--- НОВОЕ (поворот 180° + калибровка)
void screen_settings_show_screen_options(void); // <--- НОВОЕ (подменю: Calibrate + Rotate)
void screen_settings_show_platform(void);       // <--- НОВОЕ (Target Platform, задел)

#ifdef __cplusplus
}
#endif