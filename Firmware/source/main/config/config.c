#include "config.h"

#include "tape_source.h"   // TAPE_SYS_DEFAULT (маска систем)
#include "tape_player.h"   // геттеры настроек
#include "hal_backlight.h" // hal_backlight_get
#include "hal_lcd_rot.h"   // hal_lcd_get_rotation
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"

static const char *TAG = "config";

#define NVS_NAMESPACE  "zxcombine"
#define KEY_TS_XMIN    "ts_xmin"
#define KEY_TS_XMAX    "ts_xmax"
#define KEY_TS_YMIN    "ts_ymin"
#define KEY_TS_YMAX    "ts_ymax"

void config_init(void) {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS needs erase, erasing...");
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_LOGI(TAG, "NVS initialized");
}

// ------------------------------------------------------------
// Проверка наличия калибровки
// ------------------------------------------------------------
bool config_has_touch_calib(void) {
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }

    uint16_t val;
    bool ok = (nvs_get_u16(h, KEY_TS_XMIN, &val) == ESP_OK) &&
              (nvs_get_u16(h, KEY_TS_XMAX, &val) == ESP_OK) &&
              (nvs_get_u16(h, KEY_TS_YMIN, &val) == ESP_OK) &&
              (nvs_get_u16(h, KEY_TS_YMAX, &val) == ESP_OK);

    nvs_close(h);
    return ok;
}

// ------------------------------------------------------------
// Загрузка калибровки
// ------------------------------------------------------------
bool config_load_touch_calib(touch_calib_t *out) {
    if (!out) return false;

    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }

    esp_err_t e1 = nvs_get_u16(h, KEY_TS_XMIN, &out->x_min);
    esp_err_t e2 = nvs_get_u16(h, KEY_TS_XMAX, &out->x_max);
    esp_err_t e3 = nvs_get_u16(h, KEY_TS_YMIN, &out->y_min);
    esp_err_t e4 = nvs_get_u16(h, KEY_TS_YMAX, &out->y_max);

    nvs_close(h);

    if (e1 != ESP_OK || e2 != ESP_OK || e3 != ESP_OK || e4 != ESP_OK) {
        ESP_LOGW(TAG, "touch calib incomplete in NVS");
        return false;
    }

    ESP_LOGI(TAG, "touch calib loaded: X[%u..%u] Y[%u..%u]",
             out->x_min, out->x_max, out->y_min, out->y_max);
    return true;
}

// ------------------------------------------------------------
// Сохранение калибровки
// ------------------------------------------------------------
void config_save_touch_calib(const touch_calib_t *calib) {
    if (!calib) return;

    nvs_handle_t h;
    ESP_ERROR_CHECK(nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h));

    ESP_ERROR_CHECK(nvs_set_u16(h, KEY_TS_XMIN, calib->x_min));
    ESP_ERROR_CHECK(nvs_set_u16(h, KEY_TS_XMAX, calib->x_max));
    ESP_ERROR_CHECK(nvs_set_u16(h, KEY_TS_YMIN, calib->y_min));
    ESP_ERROR_CHECK(nvs_set_u16(h, KEY_TS_YMAX, calib->y_max));

    ESP_ERROR_CHECK(nvs_commit(h));
    nvs_close(h);

    ESP_LOGI(TAG, "touch calib saved: X[%u..%u] Y[%u..%u]",
             calib->x_min, calib->x_max, calib->y_min, calib->y_max);
}

// ------------------------------------------------------------
// Сброс калибровки
// ------------------------------------------------------------
void config_erase_touch_calib(void) {
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }

    nvs_erase_key(h, KEY_TS_XMIN);
    nvs_erase_key(h, KEY_TS_XMAX);
    nvs_erase_key(h, KEY_TS_YMIN);
    nvs_erase_key(h, KEY_TS_YMAX);
    nvs_commit(h);
    nvs_close(h);

    ESP_LOGI(TAG, "touch calib erased");
}

// ------------------------------------------------------------
// Загрузка/Сохранение общих настроек
// ------------------------------------------------------------
void config_load_settings(zx_settings_t *settings) {
    if (!settings) return;
    nvs_handle_t handle;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle) == ESP_OK) {
        uint8_t vol = 25, bright = 100;
        uint32_t pause = 1000;
        uint8_t tape_snd = 1, ui_snd = 1;
        uint8_t zbrd = 1; // <--- ИНИЦИАЛИЗИРОВАНО
        uint8_t wmopa = 40; // прозрачность watermark, % (дефолт)
        uint32_t sys = 0; // система (TAPE_SYS_*); 0 -> подставим дефолт ниже
        uint8_t rot = 0; // ориентация дисплея/тача (0 = 0°, 1 = 180°)
        
        nvs_get_u8(handle, "set_vol", &vol);
        nvs_get_u8(handle, "set_bright", &bright);
        nvs_get_u32(handle, "set_pause", &pause);
        nvs_get_u8(handle, "set_tsnd", &tape_snd);
        nvs_get_u8(handle, "set_usnd", &ui_snd);
        nvs_get_u8(handle, "set_zbrd", &zbrd); // <--- ЧИТАЕМ
        nvs_get_u8(handle, "set_wmopa", &wmopa);
        nvs_get_u32(handle, "set_sys", &sys);
        nvs_get_u8(handle, "set_rot", &rot);
        
        settings->volume = vol;
        settings->brightness = bright;
        settings->pause_ms = pause;
        settings->tape_sound = (tape_snd > 0);
        settings->ui_sound = (ui_snd > 0);
        settings->zx_border = (zbrd > 0); // <--- ПРИСВАИВАЕМ
        settings->watermark_opa = (wmopa <= 100) ? wmopa : 40;
        settings->system = (sys != 0) ? sys : TAPE_SYS_DEFAULT;
        settings->rotation = (rot > 1) ? 0 : rot;
        nvs_close(handle);
    } else {
        // Дефолтные значения, если NVS пустая
        settings->volume = 25;
        settings->brightness = 100;
        settings->pause_ms = 1000;
        settings->tape_sound = true;
        settings->ui_sound = true;
        settings->zx_border = true; // <--- ДЕФОЛТ
        settings->watermark_opa = 40; // дефолт
        settings->system = TAPE_SYS_DEFAULT;
        settings->rotation = 0; // дефолт: обычная альбомная ориентация
    }
}

void config_save_settings(const zx_settings_t *settings) {
    if (!settings) return;
    nvs_handle_t handle;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle) == ESP_OK) {
        nvs_set_u8(handle, "set_vol", settings->volume);
        nvs_set_u8(handle, "set_bright", settings->brightness);
        nvs_set_u32(handle, "set_pause", settings->pause_ms);
        nvs_set_u8(handle, "set_tsnd", settings->tape_sound ? 1 : 0);
        nvs_set_u8(handle, "set_usnd", settings->ui_sound ? 1 : 0);
        nvs_set_u8(handle, "set_zbrd", settings->zx_border ? 1 : 0); // <--- ПИШЕМ
        nvs_set_u8(handle, "set_wmopa", settings->watermark_opa);
        nvs_set_u32(handle, "set_sys", settings->system);
        nvs_set_u8(handle, "set_rot", settings->rotation);
        nvs_commit(handle);
        nvs_close(handle);
        ESP_LOGI(TAG, "Settings saved to NVS");
    }
}

// Собрать ТЕКУЩИЕ настройки со всех подсистем и сохранить в NVS.
// Единая точка сохранения (зовут и Settings, и плеер — громкость из модалки).
void config_save_all(void) {
    zx_settings_t s;
    s.volume        = tape_player_get_volume();
    s.brightness    = hal_backlight_get();
    s.pause_ms      = tape_player_get_pause_ms();
    s.tape_sound    = tape_player_get_tape_sound();
    s.ui_sound      = tape_player_get_ui_sound();
    s.zx_border     = tape_player_get_zx_border();
    s.watermark_opa = tape_player_get_watermark_opa();
    s.rotation      = hal_lcd_get_rotation();
    // system пока не имеет runtime-геттера (Target Platform — задел):
    // сохраняем текущее значение из NVS, чтобы не потерять.
    zx_settings_t cur;
    config_load_settings(&cur);
    s.system        = cur.system;
    config_save_settings(&s);
}