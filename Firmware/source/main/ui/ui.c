#include "ui.h"
#include "screen_splash.h"
#include "screen_main_menu.h"
#include "screen_file_browser.h"
#include "screen_tape_player.h"
#include "hal_storage.h"

#include "esp_log.h"
#include <string.h>

static const char *TAG = "ui";

static char s_last_browser_path[256] = HAL_STORAGE_MOUNT_POINT;

void ui_init(void) {
    ESP_LOGI(TAG, "UI init");
    ui_show_splash();
}

void ui_show_splash(void)      { screen_splash_show(); }
void ui_show_main_menu(void)   { screen_main_menu_show(); }

void ui_show_file_browser(browser_context_t ctx) {
    screen_file_browser_show(ctx); // <--- Передаем контекст
}

void ui_show_tape_player(const char *file_path) {
    screen_tape_player_show(file_path);
}

void ui_set_last_browser_path(const char *path) {
    if (!path) return;
    strncpy(s_last_browser_path, path, sizeof(s_last_browser_path) - 1);
    s_last_browser_path[sizeof(s_last_browser_path) - 1] = '\0';
    ESP_LOGI(TAG, "Saved browser path: %s", s_last_browser_path);
}

const char* ui_get_last_browser_path(void) {
    return s_last_browser_path;
}