#include "scr_parser.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Палитра ZX Spectrum в формате RGB565 (16 цветов)
// Первые 8 — обычные, вторые 8 — яркие (Bright)
static const uint16_t zx_palette[16] = {
    0x0000, // 0 Black
    0x0018, // 1 Blue
    0xB800, // 2 Red
    0xB818, // 3 Magenta
    0x0400, // 4 Green
    0x0418, // 5 Cyan
    0xBC00, // 6 Yellow
    0xBC18, // 7 White (Normal)
    0x0000, // 8 Bright Black
    0x001F, // 9 Bright Blue
    0xF800, // 10 Bright Red
    0xF81F, // 11 Bright Magenta
    0x07E0, // 12 Bright Green
    0x07FF, // 13 Bright Cyan
    0xFFE0, // 14 Bright Yellow
    0xFFFF  // 15 Bright White
};

bool scr_parse_to_buffer(const char *path, uint16_t *out_buf) {
    if (!path || !out_buf) return false;

    FILE *fp = fopen(path, "rb");
    if (!fp) return false;

    // Читаем весь файл (6144 байт пикселей + 768 байт атрибутов = 6912)
    uint8_t header[6912];
    size_t rd = fread(header, 1, sizeof(header), fp);
    fclose(fp);

    if (rd != sizeof(header)) return false;

    // Проходим по всем блокам 8x8 (32 колонки, 24 строки)
    for (int block_y = 0; block_y < 24; block_y++) {
        for (int block_x = 0; block_x < 32; block_x++) {
            
            // Получаем атрибут цвета для этого блока
            uint8_t attr = header[6144 + (block_y * 32) + block_x];
            
            // Разбираем атрибут (формат: Flash, Bright, Paper(3), Ink(3))
            uint8_t ink = attr & 0x07;
            uint8_t paper = (attr >> 3) & 0x07;
            uint8_t bright = (attr & 0x40) ? 1 : 0;
            
            // Если включена яркость, добавляем 8 к индексу цвета
            if (bright) {
                ink += 8;
                paper += 8;
            }

            uint16_t ink_color = zx_palette[ink];
            uint16_t paper_color = zx_palette[paper];

            // Рисуем строки внутри блока 8x8
            for (int row = 0; row < 8; row++) {
                int y = block_y * 8 + row;
                
                // Вычисляем адрес байта пикселей по уже проверенной формуле
                int bank = y / 64;
                int pixel_row = y % 8;
                int char_row = (y % 64) / 8;
                int byte_idx = (bank * 2048) + (pixel_row * 256) + (char_row * 32) + block_x;
                
                uint8_t pixel_byte = header[byte_idx];

                // Выводим 8 пикселей
                for (int bit = 7; bit >= 0; bit--) {
                    int x = block_x * 8 + (7 - bit);
                    bool is_set = (pixel_byte >> bit) & 1;
                    
                    // Если бит 1 — чернила, если 0 — бумага
                    out_buf[y * 256 + x] = is_set ? ink_color : paper_color;
                }
            }
        }
    }
    return true;
}