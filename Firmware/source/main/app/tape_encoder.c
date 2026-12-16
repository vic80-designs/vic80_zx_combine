#include "tape_encoder.h"
#include <string.h>
#include <stdio.h>
#include "esp_log.h"

static const char *TAG = "tape_encoder";

// Внутреннее состояние энкодера
static const tape_block_t *s_block = NULL;
static const uint8_t *s_data = NULL;
static size_t s_data_len = 0;

// Позиция в потоке данных
static size_t s_current_byte = 0;
static int s_current_bit = 7; // MSB first (от 7 до 0)

// Фаза генерации: 0 - пилот, 1 - sync1, 2 - sync2, 3 - данные, 4 - конец
static int s_phase = 0;
static uint32_t s_phase_counter = 0;

// Позиция в массиве Pulse Sequence (индекс полуволны; uint32 — 0x19 > 65535)
static uint32_t s_pulse_idx = 0;

// --- Модель Direct Recording (0x15): пробеги (уровень, тики) ---
// Гибрид: короткие соседние пробеги пишутся ПАРОЙ RMT-символом [A|B] без
// паразитных вставок (критично для синхронизации). Длинные дробятся через
// put_run с сохранением уровня/остатка между вызовами (без потери длительности).
// Состояние — двойной буфер пробегов: (cur) уже набран, (nxt) набран для пары.
static uint32_t s_direct_bit = 0xFFFFFFFF;  // курсор битов; 0xFFFFFFFF = не инициализировано
static uint16_t s_d_cur_lvl = 0;            // уровень текущего пробега
static uint32_t s_d_cur_ticks = 0;          // остаток тиков текущего пробега (put_run)
static int      s_d_have_cur = 0;           // 1 = cur набран (биты уже учтены)
static uint16_t s_d_nxt_lvl = 0;            // уровень следующего пробега
static uint32_t s_d_nxt_ticks = 0;          // тики следующего пробега
static int      s_d_have_nxt = 0;           // 1 = nxt набран (биты уже учтены)


void tape_encoder_init(const tape_block_t *block, const uint8_t *data, size_t data_len) {
    s_block = block;
    s_data = data;
    s_data_len = data_len;
    
    s_current_byte = 0;
    s_current_bit = 7;
    s_phase = 0;
    s_phase_counter = 0;
    s_pulse_idx = 0;
    s_direct_bit = 0xFFFFFFFF;   // сброс состояния Direct Recording
    s_d_have_cur = 0;
    s_d_have_nxt = 0;
}

// ===== RMT-лимит длительности =====
// Аппаратное поле duration RMT — 15 бит (макс 32767). Более длинные полуволны
// ОБЯЗАТЕЛЬНО разбиваем на цепочку символов с ТЕМ ЖЕ уровнем (без инверсии),
// иначе RMT обрежет длительность (напр. 36032 -> 3264, Pulse Seq Speedlock).
#define RMT_MAX_DUR 32767u

// Записать ОДНУ полуволну (level, dur) в поток RMT, разбивая длинные.
// Каждый кусок: [lvl:dur][opp:1] — 1 тик противоположного уровня (паразит 50 нс),
// НЕ duration=0 (нулевой duration обрывает RMT-транзакцию).
// ВАЖНО: level0 != level1 (RMT не удерживает уровень при равных уровнях в символе).
static size_t put_half(rmt_symbol_word_t *out, size_t *gen, size_t max,
                       uint16_t lvl, uint32_t dur) {
    size_t start = *gen;
    uint16_t opp = lvl ^ 1;
    while (dur > RMT_MAX_DUR) {
        if (*gen >= max) return *gen - start;
        out[*gen].level0 = lvl; out[*gen].duration0 = RMT_MAX_DUR;
        out[*gen].level1 = opp; out[*gen].duration1 = 1;
        (*gen)++;
        dur -= RMT_MAX_DUR;
    }
    if (dur > 0 && *gen < max) {
        out[*gen].level0 = lvl; out[*gen].duration0 = (uint16_t)dur;
        out[*gen].level1 = opp; out[*gen].duration1 = 1;
        (*gen)++;
    }
    return *gen - start;
}

// Записать ПАРУ полуволн (level a → level b).
// Если обе короткие (<= RMT_MAX_DUR) — ОДИН символ [a|b] (экономно).
// Иначе — каждая полуволна дробится независимо (put_half), НЕ синхронно;
// так уровень каждой полуволны сохраняется на всей её длине.
static size_t put_halves(rmt_symbol_word_t *out, size_t *gen, size_t max,
                         uint16_t lvl_a, uint32_t dur_a,
                         uint16_t lvl_b, uint32_t dur_b) {
    size_t start = *gen;

    if (dur_a <= RMT_MAX_DUR && dur_b <= RMT_MAX_DUR) {
        if (*gen >= max) return 0;
        if (dur_b == 0) {
            // одиночная полуволна A: [a:da][b:1]
            out[*gen].level0 = lvl_a; out[*gen].duration0 = (uint16_t)dur_a;
            out[*gen].level1 = lvl_b; out[*gen].duration1 = 1;
        } else {
            out[*gen].level0 = lvl_a; out[*gen].duration0 = (uint16_t)dur_a;
            out[*gen].level1 = lvl_b; out[*gen].duration1 = (uint16_t)dur_b;
        }
        (*gen)++;
        return *gen - start;
    }

    // Длинные — дробим независимо (сохраняя уровень каждой полуволны).
    put_half(out, gen, max, lvl_a, dur_a);
    if (dur_b > 0) put_half(out, gen, max, lvl_b, dur_b);
    return *gen - start;
}

// Записать ОДИН уровень длительностью dur_ticks (для Direct Recording).
// Возвращает число РЕАЛЬНО записанных тиков (может быть < dur_ticks при
// переполнении буфера). Сам уровень сохраняется (level0=lvl, level1=opp с 1 тиком —
// как put_half). Паразитный 1 тик противоположного уровня учитывается в остатке.
static uint32_t put_run(rmt_symbol_word_t *out, size_t *gen, size_t max,
                        uint16_t lvl, uint32_t dur_ticks) {
    uint16_t opp = lvl ^ 1;
    uint32_t done = 0;
    while (dur_ticks > 0) {
        if (*gen >= max) break;   // буфер полон
        if (dur_ticks > RMT_MAX_DUR) {
            out[*gen].level0 = lvl; out[*gen].duration0 = RMT_MAX_DUR;
            out[*gen].level1 = opp; out[*gen].duration1 = 1;
            (*gen)++;
            done += RMT_MAX_DUR;
            dur_ticks -= RMT_MAX_DUR;
        } else {
            out[*gen].level0 = lvl; out[*gen].duration0 = (uint16_t)dur_ticks;
            out[*gen].level1 = opp; out[*gen].duration1 = 1;
            (*gen)++;
            done += dur_ticks;
            dur_ticks = 0;
        }
    }
    return done;
}

// Набрать ОДИН пробег одинаковых битов из direct-потока.
// Возвращает 1 если пробег набран (lvl/ticks записаны), 0 если биты кончились.
static int d_fetch_run(uint32_t total_bits, uint32_t tick,
                       uint16_t *out_lvl, uint32_t *out_ticks) {
    if (s_direct_bit >= total_bits) return 0;
    uint16_t lvl = (s_data[s_direct_bit >> 3] >> (7 - (s_direct_bit & 7))) & 1;
    uint32_t run = 0;
    while (s_direct_bit < total_bits) {
        int b = (s_data[s_direct_bit >> 3] >> (7 - (s_direct_bit & 7))) & 1;
        if (b != lvl) break;
        run++; s_direct_bit++;
    }
    *out_lvl = lvl;
    *out_ticks = (uint32_t)((uint64_t)run * tick);
    return 1;
}

size_t tape_encoder_get_next_chunk(rmt_symbol_word_t *out_buffer, size_t max_symbols) {
    // s_data может быть NULL для «пустых» импульсных блоков (Pure Tone 0x12,
    // Pulse Sequence 0x13, Pause 0x20): там нет данных, только импульсы из timing.
    if (!s_block) return 0;

    // === Pulse Sequence (TZX 0x13): генерация массива уникальных импульсов ===
    // Чередование LOW/HIGH. Пары длинных полуволн делятся (put_halves).
    if (s_block->pulse_seq && s_block->pulse_seq_len > 0) {
        size_t generated = 0;
        uint16_t lv0 = s_block->pulse_seq_start_level & 1;   // начальный уровень (0/1)
        uint16_t lv1 = lv0 ^ 1;
        while (generated < max_symbols && s_pulse_idx < s_block->pulse_seq_len) {
            uint32_t d0 = s_block->pulse_seq[s_pulse_idx++];
            uint32_t d1 = 0;
            if (s_pulse_idx < s_block->pulse_seq_len) {
                d1 = s_block->pulse_seq[s_pulse_idx++];
            }
            put_halves(out_buffer, &generated, max_symbols, lv0, d0, lv1, d1);
        }
        return generated;
    }

    // === Direct Recording (TZX 0x15): биты payload = УРОВНИ линии ===
    // Каждый бит держит уровень bit0_len (== bit1_len). Одинаковые подряд биты
    // СКЛЕИВАЮТСЯ в пробег. Соседние КОРОТКИЕ пробеги пишутся ПАРОЙ одним
    // символом [lvlA:runA | lvlB:runB] — БЕЗ паразитных вставок (критично для
    // синхронизации). ДЛИННЫЕ пробеги дробятся через put_run с сохранением
    // уровня и остатка между вызовами (без потери длительности).
    if (s_block->direct) {
        size_t generated = 0;
        uint32_t total_bits = (uint32_t)s_data_len * 8;
        if (s_block->used_bits < 8 && s_data_len > 0) {
            total_bits = (uint32_t)(s_data_len - 1) * 8 + s_block->used_bits;
        }
        uint32_t tick = s_block->timing.bit0_len ? s_block->timing.bit0_len : 1;

        if (s_direct_bit == 0xFFFFFFFF) {   // первый вызов для блока
            s_direct_bit = 0;
            s_d_have_cur = 0;
            s_d_have_nxt = 0;
        }

        // Набрать ОДИН пробег. Возвращает 1 если набран, 0 если конец.
        #define D_FETCH(out_lvl, out_ticks)                                              \
            d_fetch_run(total_bits, tick, &(out_lvl), &(out_ticks))

        while (generated < max_symbols) {
            // 1. Обеспечить наличие cur (текущего).
            if (!s_d_have_cur) {
                uint16_t l; uint32_t t;
                if (!D_FETCH(l, t)) break;          // всё сыграно
                s_d_cur_lvl = l; s_d_cur_ticks = t; s_d_have_cur = 1;
            }
            // 2. Обеспечить наличие nxt (следующего) — если есть.
            if (!s_d_have_nxt) {
                uint16_t l; uint32_t t;
                if (D_FETCH(l, t)) { s_d_nxt_lvl = l; s_d_nxt_ticks = t; s_d_have_nxt = 1; }
            }

            // 3. Эмиссия cur (и, если короткий рядом, пары).
            if (s_d_have_nxt && s_d_cur_ticks <= RMT_MAX_DUR && s_d_nxt_ticks <= RMT_MAX_DUR) {
                // Оба короткие — ПАРА одним символом (без вставок).
                if (generated >= max_symbols) break;
                out_buffer[generated].level0 = s_d_cur_lvl;  out_buffer[generated].duration0 = (uint16_t)s_d_cur_ticks;
                out_buffer[generated].level1 = s_d_nxt_lvl;  out_buffer[generated].duration1 = (uint16_t)s_d_nxt_ticks;
                generated++;
                s_d_have_cur = 0; s_d_have_nxt = 0;
                continue;
            }

            // cur длинный (или nxt длинный) — эмитим cur через put_run (дробление).
            {
                uint32_t wrote = put_run(out_buffer, &generated, max_symbols, s_d_cur_lvl, s_d_cur_ticks);
                if (wrote == 0) break;                 // буфер полон — повторим позже
                s_d_cur_ticks -= wrote;
                if (s_d_cur_ticks > 0) continue;       // cur ещё не доигран
                // cur доигран
                if (s_d_have_nxt) {
                    // nxt становится новым cur
                    s_d_cur_lvl = s_d_nxt_lvl; s_d_cur_ticks = s_d_nxt_ticks; s_d_have_cur = 1;
                    s_d_have_nxt = 0;
                } else {
                    s_d_have_cur = 0;
                }
                continue;
            }
        }

        #undef D_FETCH
        return generated;
    }

    size_t generated = 0;

    while (generated < max_symbols) {
        
        // === ФАЗА 1: ПИЛОТ ===
        if (s_phase == 0) {
            if (s_block->timing.pilot_pulses > 0 && s_phase_counter < s_block->timing.pilot_pulses) {
                put_halves(out_buffer, &generated, max_symbols, 0, s_block->timing.pilot_len,
                           1, s_block->timing.pilot_len);
                s_phase_counter++;
                continue; // записали (возможно, несколько символов) — идём к следующему
            } else {
                s_phase = 1; // Пилота нет или он кончился — плавно переходим к синкам
                s_phase_counter = 0;
            }
        } 
        
        // === ФАЗА 2: СИНХРОСИГНАЛЫ ===
        if (s_phase == 1) {
            // ИСПРАВЛЕНО: Если в TZX блоке (например, 0x14) синков нет, мгновенно прыгаем в данные!
            if (s_block->timing.sync1_len == 0 && s_block->timing.sync2_len == 0) {
                s_phase = 2; 
            } else {
                put_halves(out_buffer, &generated, max_symbols, 0, s_block->timing.sync1_len,
                           1, s_block->timing.sync2_len);
                s_phase = 2; // После синков переходим к данным
                continue;
            }
        }
        
        if (s_phase == 2) {
            // === ФАЗА 3: ДАННЫЕ ===
            if (s_current_byte >= s_data_len) {
                s_phase = 3; // Конец данных блока
                break;
            }

            uint8_t byte = s_data[s_current_byte];
            uint32_t bit_dur = ((byte >> s_current_bit) & 1) ? s_block->timing.bit1_len : s_block->timing.bit0_len;

            put_halves(out_buffer, &generated, max_symbols, 0, bit_dur, 1, bit_dur);

            // Сдвигаем указатель битов
            s_current_bit--;
            
            // Проверяем: если это САМЫЙ ПОСЛЕДНИЙ байт блока, и мы работаем в режиме Pure Data (0x14)
            // (определяем режим по нулевым синкам и used_bits < 8)
            if (s_block->timing.sync1_len == 0 && s_block->used_bits > 0 && s_block->used_bits < 8) {
                // Если мы находимся на последнем байте payload (перед чексуммой, которой в 0x14 нет)
                if (s_current_byte == s_data_len - 1) {
                    int bits_sent = 7 - s_current_bit;
                    if (bits_sent >= s_block->used_bits) {
                        // Отрезаем хвост! Принудительно завершаем блок
                        s_phase = 3;
                        break;
                    }
                }
            }

            if (s_current_bit < 0) {
                s_current_bit = 7;
                s_current_byte++;
            }
        }
        else {
            // === КОНЕЦ БЛОКА ===
            break;
        }
    }

    return generated;
}

// Заглушка для совместимости API (сквозной уровень — в модели TZXDuino, rc11+).
void tape_encoder_reset_level(void) {
    // no-op в rc9-модели энкодера
}
