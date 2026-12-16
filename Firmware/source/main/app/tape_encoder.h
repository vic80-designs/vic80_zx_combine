#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "driver/rmt_tx.h"
#include "tape_source.h"

#ifdef __cplusplus
extern "C" {
#endif

// Максимальное количество символов (импульсов) в одном чанке.
// 1024 символа * 4 байта = 4 КБ памяти. Проверенное значение.
#define TAPE_ENCODER_CHUNK_SIZE 1024

// Инициализация энкодера перед началом нового блока.
// data_len — реальный размер data (flag + payload + опционально checksum)
void tape_encoder_init(const tape_block_t *block, const uint8_t *data, size_t data_len);

// Сброс сквозного уровня сигнала (вызывать при загрузке нового файла).
void tape_encoder_reset_level(void);

// Генерация следующего куска импульсов.
// Возвращает количество сгенерированных символов.
// Если возвращает 0 — блок закончился.
size_t tape_encoder_get_next_chunk(rmt_symbol_word_t *out_buffer, size_t max_symbols);

#ifdef __cplusplus
}
#endif