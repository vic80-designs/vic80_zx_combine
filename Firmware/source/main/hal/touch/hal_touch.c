#include "hal_touch.h"
#include "board_pins.h"

#include "driver/spi_master.h"
#include "esp_log.h"

#include <string.h>

static const char *TAG = "hal_touch";

static spi_device_handle_t s_touch_spi = NULL;

// Разворот тач-панели относительно дисплея (согласовано с hal_lcd_set_rotation).
// Панель XPT2046 физически разведена нестандартно, поэтому всегда нужен swap осей.
//   rotation = 0 → x = 4095 - raw_y, y = 4095 - raw_x   (swap + инверсия обеих)
//   rotation = 1 → x = raw_y,        y = raw_x          (только swap/транспонирование)
static uint8_t s_touch_rotation = 0;

void hal_touch_set_flip(uint8_t rot) {
    s_touch_rotation = (rot > 1) ? 0 : rot;
}

// ------------------------------------------------------------
// Одна транзакция: отправляем команду, читаем 16 бит ответа
// XPT2046 возвращает 12-битное значение, сдвинутое влево
// ------------------------------------------------------------
static uint16_t touch_read_channel(uint8_t cmd) {
    uint8_t tx[3] = { cmd, 0x00, 0x00 };
    uint8_t rx[3] = { 0 };

    spi_transaction_t t = {
        .length    = 3 * 8,
        .tx_buffer = tx,
        .rx_buffer = rx,
    };

    if (spi_device_transmit(s_touch_spi, &t) != ESP_OK) {
        return 0;
    }

    // 12-битный результат в старших битах 16-битного слова.
    // Сдвигаем на 3 бита вправо и маскируем.
    uint16_t val = ((uint16_t)(rx[1] << 8) | rx[2]) >> 3;
    return val & 0x0FFF;
}

// ------------------------------------------------------------
// Инициализация
// ------------------------------------------------------------
void hal_touch_init(void) {
    spi_bus_config_t buscfg = {
        .mosi_io_num     = PIN_TS_MOSI,
        .miso_io_num     = PIN_TS_MISO,
        .sclk_io_num     = PIN_TS_CLK,
        .quadwp_io_num   = -1,
        .quadhd_io_num   = -1,
        .max_transfer_sz = 4096,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI3_HOST, &buscfg, SPI_DMA_CH_AUTO));

    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = 1500000,   // 1.5 МГц — как в старом проекте
        .mode           = 0,
        .spics_io_num   = PIN_TS_CS,
        .queue_size     = 1,
    };
    ESP_ERROR_CHECK(spi_bus_add_device(SPI3_HOST, &devcfg, &s_touch_spi));

    ESP_LOGI(TAG, "XPT2046 initialized (HSPI/SPI3)");
}

// ------------------------------------------------------------
// Чтение с фильтрацией
// ------------------------------------------------------------
bool hal_touch_read_raw(uint16_t *x, uint16_t *y) {
    // 1. Проверка давления (Z1). Если никто не давит — выходим.
    uint16_t z1 = touch_read_channel(0xB1);
    if (z1 < 50 || z1 > 4000) {
        return false;
    }

    // 2. Усредняем 4 замера по X и Y
    uint32_t sum_x = 0, sum_y = 0;
    int      valid = 0;

    for (int i = 0; i < 4; i++) {
        uint16_t rx = touch_read_channel(0xD1);   // X
        uint16_t ry = touch_read_channel(0x91);   // Y

        if (rx > 100 && rx < 4000 && ry > 100 && ry < 4000) {
            sum_x += rx;
            sum_y += ry;
            valid++;
        }
    }

    if (valid < 3) {
        return false;
    }

    uint16_t raw_x = sum_x / valid;
    uint16_t raw_y = sum_y / valid;

    // ------------------------------------------------------------
    // Разворот тач-панели относительно дисплея.
    // Панель XPT2046 разведена нестандартно: всегда нужен swap осей (X<->Y).
    //   rotation = 0 → swap + инверсия обеих (v -> 4095 - v)
    //   rotation = 1 → только swap (транспонирование)
    // Согласовано с hal_lcd_set_rotation.
    // ------------------------------------------------------------
    const uint16_t ADC_MAX = 4095;
    uint16_t fixed_x, fixed_y;
    if (s_touch_rotation == 0) {
        fixed_x = ADC_MAX - raw_y;
        fixed_y = ADC_MAX - raw_x;
    } else {
        fixed_x = raw_y;
        fixed_y = raw_x;
    }

    *x = fixed_x;
    *y = fixed_y;
    return true;
}