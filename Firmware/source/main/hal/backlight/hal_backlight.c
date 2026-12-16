#include "hal_backlight.h"
#include "board_pins.h"

#include "driver/ledc.h"
#include "esp_log.h"

static const char *TAG = "backlight";

// ============================================================
// LEDC конфигурация
// ============================================================
// ВАЖНО: используем LEDC_TIMER_1 и LEDC_CHANNEL_1, чтобы не
// конфликтовать с пищалкой (LEDC_TIMER_0 / LEDC_CHANNEL_0).
// ============================================================
#define BL_LEDC_MODE     LEDC_LOW_SPEED_MODE
#define BL_LEDC_TIMER    LEDC_TIMER_1
#define BL_LEDC_CHANNEL  LEDC_CHANNEL_1
#define BL_LEDC_RES      LEDC_TIMER_10_BIT
#define BL_LEDC_FREQ_HZ  20000    // 20 кГц — выше слуха и мерцания
#define BL_DUTY_MAX      1023     // 10 бит

static uint8_t s_brightness  = 0;
static bool    s_initialized = false;

// ------------------------------------------------------------
// Инициализация
// ------------------------------------------------------------
esp_err_t hal_backlight_init(void) {
    if (s_initialized) return ESP_OK;

#if PIN_LCD_BL < 0
    ESP_LOGW(TAG, "PIN_LCD_BL не задан — подсветка недоступна");
    return ESP_ERR_INVALID_STATE;
#endif

    // --- Таймер ---
    ledc_timer_config_t t = {
        .speed_mode      = BL_LEDC_MODE,
        .duty_resolution = BL_LEDC_RES,
        .timer_num       = BL_LEDC_TIMER,
        .freq_hz         = BL_LEDC_FREQ_HZ,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    esp_err_t err = ledc_timer_config(&t);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ledc_timer_config failed: %s", esp_err_to_name(err));
        return err;
    }

    // --- Канал ---
    ledc_channel_config_t c = {
        .gpio_num   = PIN_LCD_BL,
        .speed_mode = BL_LEDC_MODE,
        .channel    = BL_LEDC_CHANNEL,
        .timer_sel  = BL_LEDC_TIMER,
        .duty       = 0,          // старт — выключено
        .hpoint     = 0,
    };
    err = ledc_channel_config(&c);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ledc_channel_config failed: %s", esp_err_to_name(err));
        return err;
    }

    s_initialized = true;
    s_brightness  = 0;
    ESP_LOGI(TAG, "Backlight init OK (GPIO %d, %d Hz, 10-bit)",
             PIN_LCD_BL, BL_LEDC_FREQ_HZ);
    return ESP_OK;
}

// ------------------------------------------------------------
// Установка яркости (0..100%)
// ------------------------------------------------------------
void hal_backlight_set(uint8_t percent) {
    if (!s_initialized) return;
    if (percent > 100) percent = 100;

    uint32_t duty = (BL_DUTY_MAX * percent) / 100;
    ledc_set_duty(BL_LEDC_MODE, BL_LEDC_CHANNEL, duty);
    ledc_update_duty(BL_LEDC_MODE, BL_LEDC_CHANNEL);

    s_brightness = percent;
    ESP_LOGI(TAG, "Brightness: %u%%", percent);
}

// ------------------------------------------------------------
// Получить текущую яркость
// ------------------------------------------------------------
uint8_t hal_backlight_get(void) {
    return s_brightness;
}