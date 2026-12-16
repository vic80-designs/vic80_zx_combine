#pragma once

#include "screen_file_browser.h" // Для browser_context_t
#include "screen_settings.h"

#ifdef __cplusplus
extern "C" {
#endif

// Инициализация UI (показывает splash-экран)
void ui_init(void);

// Навигация между экранами
void ui_show_splash(void);
void ui_show_main_menu(void);
void ui_show_file_browser(browser_context_t ctx); // <--- Добавлен аргумент
void ui_show_tape_player(const char *file_path);
void ui_show_cassette_test(void);

// Сохранение/восстановление пути браузера
void ui_set_last_browser_path(const char *path);
const char* ui_get_last_browser_path(void);

#ifdef __cplusplus
}
#endif