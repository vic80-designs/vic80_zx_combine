#include "hal_piezo.h"
#include "board_pins.h"
#include "driver/ledc.h"
#include "esp_log.h"

static const char *TAG = "hal_piezo";
static uint8_t s_volume = 25;

// Используем Таймер 2 и Канал 2 (0 и 1 заняты)
#define PIEZO_VOL_LEDC_MODE    LEDC_LOW_SPEED_MODE
#define PIEZO_VOL_LEDC_TIMER   LEDC_TIMER_2
#define PIEZO_VOL_LEDC_CHAN    LEDC_CHANNEL_2
#define PIEZO_VOL_LEDC_RES     LEDC_TIMER_8_BIT // 8 бит (0-255) достаточно для громкости

esp_err_t hal_piezo_init(void) {
    ESP_LOGI(TAG, "Init Piezo Volume PWM on GPIO %d", PIN_PIEZO_VOL);

    ledc_timer_config_t timer_cfg = {
        .speed_mode      = PIEZO_VOL_LEDC_MODE,
        .duty_resolution = PIEZO_VOL_LEDC_RES,
        .timer_num       = PIEZO_VOL_LEDC_TIMER,
        .freq_hz         = 20000, // 20 кГц (выше слуха, чтобы не пищало от ШИМ)
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    esp_err_t err = ledc_timer_config(&timer_cfg);
    if (err != ESP_OK) return err;

    ledc_channel_config_t chan_cfg = {
        .gpio_num   = PIN_PIEZO_VOL, // Пин громкости (LEDC ШИМ -> RC -> база Q1)
        .speed_mode = PIEZO_VOL_LEDC_MODE,
        .channel    = PIEZO_VOL_LEDC_CHAN,
        .intr_type  = LEDC_INTR_DISABLE,
        .timer_sel  = PIEZO_VOL_LEDC_TIMER,
        .duty       = 0,
        .hpoint     = 0,
    };
    err = ledc_channel_config(&chan_cfg);
    
    if (err == ESP_OK) {
        hal_piezo_set_volume(s_volume);
    }
    return err;
}

void hal_piezo_set_volume(uint8_t percent) {
    if (percent > 100) percent = 100;
    
    // Важно: сохраняем ЛИНЕЙНОЕ значение (для иконок UI)
    s_volume = percent; 
    
    // Калиброванная зависимость (измерено на слух):
    //   UI 0%   -> duty 0    (mute)
    //   UI 1%   -> duty 28   (10% скважности — порог слышимости)
    //   UI 99%  -> duty 229  (90% скважности — максимум)
    //   UI 100% -> duty 255  (полка сверху)
    uint32_t duty;
    if (percent == 0) {
        duty = 0;
    } else if (percent >= 100) {
        duty = 255;
    } else {
        // Рабочий участок duty 28..229 растянут на UI 1..99
        duty = 28 + ((uint32_t)(percent - 1) * (229 - 28)) / 98;
    }
    
    ledc_set_duty(PIEZO_VOL_LEDC_MODE, PIEZO_VOL_LEDC_CHAN, duty);
    ledc_update_duty(PIEZO_VOL_LEDC_MODE, PIEZO_VOL_LEDC_CHAN);
}

uint8_t hal_piezo_get_volume(void) {
    return s_volume;
}