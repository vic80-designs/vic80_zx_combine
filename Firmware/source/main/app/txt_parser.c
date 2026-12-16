#include "txt_parser.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "txt_parser";

static size_t append_utf8(char *out, size_t out_idx, uint16_t codepoint) {
    if (codepoint < 0x80) {
        out[out_idx++] = (char)codepoint;
    } else if (codepoint < 0x800) {
        out[out_idx++] = (char)(0xC0 | (codepoint >> 6));
        out[out_idx++] = (char)(0x80 | (codepoint & 0x3F));
    } else {
        out[out_idx++] = (char)(0xE0 | (codepoint >> 12));
        out[out_idx++] = (char)(0x80 | ((codepoint >> 6) & 0x3F));
        out[out_idx++] = (char)(0x80 | (codepoint & 0x3F));
    }
    return out_idx;
}

char* txt_load_and_convert(const char *path, txt_encoding_t enc) {
    ESP_LOGI(TAG, "Opening: %s", path);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        ESP_LOGE(TAG, "fopen failed!");
        return NULL;
    }

    fseek(fp, 0, SEEK_END);
    long file_size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    ESP_LOGI(TAG, "File size: %ld bytes", file_size);

    if (file_size <= 0 || file_size > 1024 * 1024) { // Лимит 1МБ
        ESP_LOGE(TAG, "File size invalid (must be 1..1MB)");
        fclose(fp);
        return NULL;
    }

    // Выделяем память под исходный файл в PSRAM
    uint8_t *raw = heap_caps_malloc(file_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!raw) {
        ESP_LOGE(TAG, "Failed to alloc raw buffer (%ld bytes)", file_size);
        fclose(fp);
        return NULL;
    }
    
    size_t read_bytes = fread(raw, 1, file_size, fp);
    fclose(fp);
    
    if (read_bytes != file_size) {
        ESP_LOGE(TAG, "fread failed (%u / %ld)", (unsigned)read_bytes, file_size);
        heap_caps_free(raw);
        return NULL;
    }

    // Проверка на BOM UTF-8
    bool is_utf8_bom = (file_size >= 3 && raw[0] == 0xEF && raw[1] == 0xBB && raw[2] == 0xBF);
    if (is_utf8_bom) enc = TXT_ENC_UTF8;

    // Выделяем память под UTF-8 (максимум 2 байта на символ + \0) в PSRAM
    char *out_buf = heap_caps_malloc(file_size * 2 + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!out_buf) {
        ESP_LOGE(TAG, "Failed to alloc out_buf (%ld bytes)", file_size * 2 + 1);
        heap_caps_free(raw);
        return NULL;
    }

    size_t out_idx = 0;
    size_t start = is_utf8_bom ? 3 : 0;

    for (long i = start; i < file_size; i++) {
        uint8_t c = raw[i];
        
        if (enc == TXT_ENC_UTF8) {
            out_buf[out_idx++] = (char)c;
        } else {
            uint16_t cp = c;
            if (enc == TXT_ENC_CP1251) {
                if (c >= 0xC0 && c <= 0xDF) cp = 0x0410 + (c - 0xC0);
                else if (c >= 0xE0) cp = 0x0430 + (c - 0xE0);
                else if (c == 0xA8) cp = 0x0401;
                else if (c == 0xB8) cp = 0x0451;
            } else if (enc == TXT_ENC_CP866) {
                if (c >= 0x80 && c <= 0x9F) cp = 0x0410 + (c - 0x80);
                else if (c >= 0xA0 && c <= 0xAF) cp = 0x0430 + (c - 0xA0);
                else if (c >= 0xE0 && c <= 0xEF) cp = 0x0440 + (c - 0xE0);
                else if (c == 0xF0) cp = 0x0401;
                else if (c == 0xF1) cp = 0x0451;
            }
            out_idx = append_utf8(out_buf, out_idx, cp);
        }
    }
    
    out_buf[out_idx] = '\0';
    heap_caps_free(raw);
    
    ESP_LOGI(TAG, "Converted successfully. Result length: %u bytes", (unsigned)out_idx);
    return out_buf;
}