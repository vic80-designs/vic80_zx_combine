#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "driver/rmt_tx.h"
#include "tape_source.h"

#ifdef __cplusplus
extern "C" {
#endif

// Инициализация RMT TX (Tape Out) и RMT TX (Piezo)
esp_err_t hal_tape_init(void);

// Отправка готового массива импульсов в RMT.
// Больше никаких пилотов и битов — только чистый транспорт.
esp_err_t hal_tape_send_pulses(rmt_symbol_word_t *symbols, size_t count);

// Проверка, закончил ли RMT передачу
bool hal_tape_is_busy(void);
int hal_tape_get_in_flight(void);

// Мгновенная остановка передачи (очистка FIFO RMT)
void hal_tape_abort(void);

// Полная остановка: мгновенная тишина (пересоздание каналов).
// Использовать для команд прерывания (STOP/PAUSE/SEEK/LOAD).
// НЕ вызывать при бесшовном стыке блоков (там просто rmt_transmit).
void hal_tape_stop_all(void);

// Зарегистрировать задачу плеера для нотификации при освобождении RMT
// (вместо polling/сна — задача просыпается ровно когда освободилось место)
void hal_tape_set_player_task(void *task);

// Удержание линии Tape OUT в LOW на время паузы (ms).
// Нужно, потому что после передачи RMT оставляет последний уровень,
// а Spectrum на паузе ожидает тишину (LOW). Особенно критично для Speedlock.
// Реализовано через поток LOW-символов в RMT (непрерывно, без разрыва).
void hal_tape_send_idle_low(uint32_t ms);

// Пауза на уровне HIGH (удержание вверху). Для блоков, чей сигнал оканчивается
// на HIGH (Turbo/Speedlock: «широкий импульс» в паузе = удержание HIGH).
void hal_tape_send_idle_high(uint32_t ms);

// Немедленно прижать линию Tape OUT к LOW (для PAUSE/STOP).
// Останавливает текущую передачу и ставит низкий уровень, чтобы Spectrum
// не «слышал» фон в паузе (иначе — ложные полосы загрузки, срыв Speedlock).
void hal_tape_idle_low_now(void);

// Воспроизвести короткий системный клик
void hal_tape_play_click(void);

// Управление звуком ленты (пилот и данные)
void hal_tape_set_tape_sound(bool enabled);
bool hal_tape_get_tape_sound(void);

#ifdef __cplusplus
}
#endif