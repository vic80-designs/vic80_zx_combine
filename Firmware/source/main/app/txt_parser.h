#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    TXT_ENC_UTF8 = 0,
    TXT_ENC_CP1251,
    TXT_ENC_CP866
} txt_encoding_t;

// Читает файл в буфер и конвертирует в UTF-8. 
// Возвращает указатель на строку (в PSRAM) или NULL при ошибке.
// Вызывающий код должен освободить память через heap_caps_free().
char* txt_load_and_convert(const char *path, txt_encoding_t enc);

#ifdef __cplusplus
}
#endif