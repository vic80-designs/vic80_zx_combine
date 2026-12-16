#include <cstdio>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#include "lvgl.h"

#include "version.h"
#include "board_pins.h"
#include "config.h"
#include "hal_lcd.h"
#include "hal_touch.h"
#include "hal_storage.h"
#include "hal_backlight.h"
#include "hal_tape.h"
#include "hal_piezo.h"
#include "tape_player.h"
#include "lv_port_disp.h"
#include "lv_port_indev.h"
#include "theme.h"
#include "ui.h"

static const char *TAG = "zx_combine";

extern "C" void app_main(void) {
    ESP_LOGI(TAG, "=== ZX Combine %s ===", ZX_COMBINE_VERSION);
    ESP_LOGI(TAG, "Build: %s", ZX_COMBINE_BUILD_DATE);
    ESP_LOGI(TAG, "=== ZX Combine boot ===");

    // 1. NVS
    config_init();

    // 2. Дисплей (LovyanGFX)
    hal_lcd_init();
    lgfx::LGFX_Device *lcd = hal_lcd_get();
    lcd->fillScreen(TFT_BLACK);

    // 2.1 Подсветка дисплея (GPIO 7 → LEDC → Y1)
    // Пока включаем на максимум. В будущем — яркость через UI.
    if (hal_backlight_init() == ESP_OK) {
    }

    // 3. Тач — СОЗДАЁТ шину SPI3
    hal_touch_init();

    // 4. SD-карта — использует ту же SPI3
    if (hal_storage_init()) {
        ESP_LOGI(TAG, "SD card OK");
        hal_storage_list_dir("/sdcard");   // Диагностика
    } else {
        ESP_LOGW(TAG, "SD card not available");
    }

    // 5. Инициализация Tape (RMT TX) и Задачи-Плеера
    // Теперь это единый блок. RMT-канал создается один раз при старте.
    if (hal_tape_init() == ESP_OK) {
        ESP_LOGI(TAG, "Tape RMT init OK");
    } else {
        ESP_LOGE(TAG, "Tape RMT init failed!");
    }

    // Инициализация ЦАП для регулировки громкости пищалки (GPIO 17)
    if (hal_piezo_init() == ESP_OK) {
        ESP_LOGI(TAG, "Piezo DAC init OK");
    } else {
        ESP_LOGE(TAG, "Piezo DAC init failed!");
    }
    
    if (tape_player_init() != ESP_OK) {
        ESP_LOGE(TAG, "Tape Player task init failed!");
    }

    zx_settings_t settings;
    config_load_settings(&settings);
    
    hal_backlight_set(settings.brightness);
    tape_player_set_volume(settings.volume);
    tape_player_set_pause_ms(settings.pause_ms);
    tape_player_set_tape_sound(settings.tape_sound);
    tape_player_set_ui_sound(settings.ui_sound);
    tape_player_set_zx_border(settings.zx_border);
    tape_player_set_watermark_opa(settings.watermark_opa);
    
    // Ориентация дисплея/тача (0 = 0°, 1 = 180°) — применяем до LVGL.
    hal_lcd_set_rotation(settings.rotation);
    hal_touch_set_flip(settings.rotation);
    
    ESP_LOGI(TAG, "Settings loaded: vol=%d, bright=%d, pause=%lu, rot=%u", 
             settings.volume, settings.brightness, (unsigned long)settings.pause_ms,
             settings.rotation);

    // 6. Калибровка тача: если в NVS нет — запустить процедуру.
    //    (Сброс калибровки теперь делается через Settings → Rotate Screen 180,
    //     а не разовой правкой здесь.)
    if (!hal_touch_load_calibration()) {
        ESP_LOGW(TAG, "No calibration — starting calibration");

        lcd->setTextColor(TFT_YELLOW, TFT_BLACK);
        lcd->drawString("No calibration.", 20, 60, 2);
        lcd->drawString("Starting...", 20, 90, 2);
        vTaskDelay(pdMS_TO_TICKS(1500));

        if (!hal_touch_run_calibration()) {
            ESP_LOGE(TAG, "Calibration failed — restarting to retry");

            lcd->fillScreen(TFT_BLACK);
            lcd->setTextColor(TFT_RED, TFT_BLACK);
            lcd->drawString("Calibration failed", 30, 100, 2);
            lcd->drawString("Restarting...", 30, 130, 2);

            // Не «кирпичим» устройство: перезагружаемся и повторяем калибровку.
            vTaskDelay(pdMS_TO_TICKS(2000));
            esp_restart();
        }
    } else {
        ESP_LOGI(TAG, "Calibration loaded from NVS");
    }

    // 7. Чистим экран перед передачей LVGL
    lcd->fillScreen(TFT_BLACK);

    // 8. Инициализация LVGL
    lv_init();
    lv_port_disp_init();
    lv_port_indev_init();
    theme_init();

    // 9. Первый экран
    ui_init();

    ESP_LOGI(TAG, "=== Entering LVGL main loop ===");

    // 10. Главный цикл LVGL
    while (1) {
        lv_timer_handler();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}