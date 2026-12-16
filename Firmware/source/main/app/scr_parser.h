#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Читает .scr файл и заполняет буфер out_buf (размер 256x192)
// Используем чистый uint16_t для формата RGB565
bool scr_parse_to_buffer(const char *path, uint16_t *out_buf);

#ifdef __cplusplus
}
#endif