#include "hal_lcd.h"
#include "board_pins.h"

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#include "esp_log.h"

static const char *TAG = "hal_lcd";

// ============================================================
// Конфигурация LovyanGFX под ILI9341
// ============================================================
class LGFX : public lgfx::LGFX_Device {
    lgfx::Panel_ILI9341 _panel;
    lgfx::Bus_SPI       _bus;

public:
    LGFX() {
        {
            auto cfg = _bus.config();
            cfg.spi_host    = SPI2_HOST;
            cfg.spi_mode    = 3;
            cfg.freq_write  = 40000000;
            cfg.freq_read   = 16000000;
            cfg.spi_3wire   = false;
            cfg.use_lock    = true;
            cfg.dma_channel = SPI_DMA_CH_AUTO;
            cfg.pin_sclk    = PIN_LCD_CLK;
            cfg.pin_mosi    = PIN_LCD_MOSI;
            cfg.pin_miso    = PIN_LCD_MISO;
            cfg.pin_dc      = PIN_LCD_DC;
            _bus.config(cfg);
            _panel.setBus(&_bus);
        }
        {
            auto cfg = _panel.config();
            cfg.pin_cs           = PIN_LCD_CS;
            cfg.pin_rst          = PIN_LCD_RST;
            cfg.pin_busy         = -1;
            cfg.panel_width      = 240;
            cfg.panel_height     = 320;
            cfg.memory_width     = 240;
            cfg.memory_height    = 320;
            cfg.offset_x         = 0;
            cfg.offset_y         = 0;
            cfg.offset_rotation  = 0;
            cfg.dummy_read_pixel = 0;
            cfg.dummy_read_bits  = 0;
            cfg.readable         = true;
            cfg.invert           = false;
            cfg.rgb_order        = false;
            cfg.dlen_16bit       = false;
            cfg.bus_shared       = false;
            _panel.config(cfg);
        }
        setPanel(&_panel);
    }
};

static LGFX s_lcd;

// Текущая ориентация: 0 = setRotation(3) (базовое положение), 1 = setRotation(1) (180°).
// Оба режима дают физически 320×240, поэтому LVGL крутить не нужно (см. lv_port_disp).
// Значение 0 по умолчанию — согласовано с разворотом тача (hal_touch).
static uint8_t s_rotation = 0;

void hal_lcd_set_rotation(uint8_t rot) {
    s_rotation = (rot > 1) ? 0 : rot;
    s_lcd.setRotation(s_rotation ? 1 : 3);
    s_lcd.fillScreen(TFT_BLACK);
}

uint8_t hal_lcd_get_rotation(void) {
    return s_rotation;
}

void hal_lcd_init(void) {
    s_lcd.init();
    s_lcd.setRotation(s_rotation ? 1 : 3);
    s_lcd.fillScreen(TFT_BLACK);
    ESP_LOGI(TAG, "Display ILI9341 initialized (rotation=%u)", s_rotation);
}

LGFX_Device* hal_lcd_get(void) {
    return &s_lcd;
}