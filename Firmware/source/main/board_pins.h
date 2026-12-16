#pragma once

// ============================================================
// Раскладка пинов ZX Combine
// Поддерживает: ESP32-D0WD-V3 и ESP32-S3 N16R8
// ============================================================

#if CONFIG_IDF_TARGET_ESP32
// ============================================================
// ESP32-D0WD-V3 (старая плата)
// ============================================================

// --- Дисплей ILI9341 (VSPI / SPI2) ---
#define PIN_LCD_MOSI    23
#define PIN_LCD_MISO    19
#define PIN_LCD_CLK     18
#define PIN_LCD_CS      5
#define PIN_LCD_DC      2
#define PIN_LCD_RST     4
#define PIN_LCD_BL      7

// --- Тач XPT2046 (HSPI / SPI3) ---
#define PIN_TS_CLK      14
#define PIN_TS_MOSI     13
#define PIN_TS_MISO     25
#define PIN_TS_CS       27
#define PIN_TS_IRQ      26

// --- SD-карта (SPI3, общая с тачем) ---
#define PIN_SD_CS       33

// --- Tape (RMT) ---
#define PIN_TAPE_OUT    17
#define PIN_TAPE_IN     16

// --- Пищалка (LEDC) ---
#define PIN_PIEZO       32

// --- Громкость пищалки (LEDC ШИМ -> RC-фильтр -> база Q1) ---
#define PIN_PIEZO_VOL   17

#elif CONFIG_IDF_TARGET_ESP32S3
// ============================================================
// ESP32-S3 N16R8 (новая плата)
// ВНИМАНИЕ: GPIO26-37 заняты flash/PSRAM — не использовать!
// ============================================================

// --- Дисплей ILI9341 (SPI2/FSPI) ---
#define PIN_LCD_MOSI    11
#define PIN_LCD_MISO    13
#define PIN_LCD_CLK     12
#define PIN_LCD_CS      10
#define PIN_LCD_DC      9
#define PIN_LCD_RST     8
#define PIN_LCD_BL      7

// --- Тач XPT2046 (SPI3/HSPI) ---
#define PIN_TS_CLK      5
#define PIN_TS_MOSI     4
#define PIN_TS_MISO     6
#define PIN_TS_CS       15
#define PIN_TS_IRQ      16

// --- SD-карта (SPI3, общая с тачем) ---
#define PIN_SD_CS       14

// --- Tape (RMT) ---
#define PIN_TAPE_OUT    18
#define PIN_TAPE_IN     16

// --- Пищалка (LEDC) ---
#define PIN_PIEZO       2

// --- Громкость пищалки (LEDC ШИМ -> RC-фильтр -> база Q1) ---
#define PIN_PIEZO_VOL   17

#else
#error "Unsupported target: only ESP32 and ESP32-S3 are supported"
#endif