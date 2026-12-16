#include "tzx_parser.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

// ── miniz (zlib inflate) ────────────────────────────────────────────
// LovyanGFX компилирует lgfx_miniz.c c MINIZ_NO_ZLIB_APIS (mz_uncompress
// вырезан). Поэтому у нас СВОЙ экземпляр miniz: main/app/tape_miniz.c
// (тот же miniz v1.15, префикс tape_mz_, zlib-API ВКЛЮЧЁН).
typedef unsigned long tape_mz_ulong;
int tape_mz_uncompress(unsigned char *pDest, tape_mz_ulong *pDest_len,
                       const unsigned char *pSource, tape_mz_ulong source_len);

static const char *TAG = "tzx_parser";

// Вспомогательная функция: разбор 19-байтового ZX-заголовка
static void parse_zx_header(tape_block_t *b, const uint8_t *header) {
    b->meta.hdr_type = (tape_hdr_type_t)header[1];
    memcpy(b->meta.name, &header[2], 10);
    b->meta.name[10] = '\0';
    for (int i = 9; i >= 0 && b->meta.name[i] == ' '; i--) b->meta.name[i] = '\0';

    b->meta.length = (uint16_t)(header[12] | (header[13] << 8));
    b->meta.param1 = (uint16_t)(header[14] | (header[15] << 8));
    b->meta.param2 = (uint16_t)(header[16] | (header[17] << 8));
}

// Пересчёт T-states (3.5 МГц) в тики RMT (20 МГц): ts * 20e6/3.5e6 = ts * 4886/855.
// ВАЖНО: тип результата — uint32_t (НЕ uint16_t!). При ts до 65535 получается до
// ~374000 тиков, что не влезает в uint16 (был бы clamp/обрезка). Дробление до
// 15-битного лимита RMT (32767) выполняет put_halves в энкодере.
#define T_STATE_TO_TICKS(val) ((uint32_t)((uint32_t)(val) * 4886u / 855u))

// Выделение pulse_seq: сначала пробуем ВНУТРЕННЮЮ RAM (энкодер читает её быстро,
// без кэш-промахов PSRAM — меньше джиттера RMT), при неудаче — PSRAM.
// Выделение pulse_seq: мелкие (0x13, до порога) — во ВНУТРЕННЕЙ RAM (быстрое
// чтение энкодером), крупные (0x19, десятки КБ) — в PSRAM. Иначе крупный 0x19
// съедает внутреннюю RAM (нужна для s_buf DMA!), накапливается фрагментация ->
// при старте не находится DMA-буфер -> сброс.
#define PULSE_SEQ_INTERNAL_MAX  (32 * 1024)   // байт

// Текущий уровень сигнала линии (0=LOW, 1=HIGH). Меняется блоком 0x2B
// (Set Signal Level). Используется как стартовый для 0x18 (CSW), т.к. CSW
// сам не хранит полярность. Значение сохраняется между блоками.
static int s_signal_level = 0;

static uint16_t *pulse_seq_alloc(size_t count) {
    if (count == 0) count = 1;
    size_t bytes = count * sizeof(uint16_t);
    if (bytes <= PULSE_SEQ_INTERNAL_MAX) {
        uint16_t *p = heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (p) return p;
    }
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

static uint16_t *pulse_seq_realloc(uint16_t *old, size_t count) {
    if (count == 0) count = 1;
    size_t bytes = count * sizeof(uint16_t);
    // Для роста в PSRAM (крупные 0x19) — без переключения пулов.
    if (bytes > PULSE_SEQ_INTERNAL_MAX) {
        uint16_t *p = heap_caps_realloc(old, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (p) return p;
    }
    uint16_t *p = heap_caps_realloc(old, bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (p) return p;
    return heap_caps_realloc(old, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

// ------------------------------------------------------------------
// TZX 0x19 Generalized Data Block.
// Разворачивает таблицы символов (пилот + данные) в единый поток полуволн
// (чередование уровней) -> b->pulse_seq/_len/_start_level.
// Буфер расширяемый (realloc в PSRAM): размер заранее неизвестен (PRLE может
// развернуть один символ в десятки тысяч повторов).
// ------------------------------------------------------------------
typedef struct { uint16_t *buf; uint32_t n; uint32_t cap; } tzx19_seq_t;

static int tzx19_reserve(tzx19_seq_t *s, uint32_t extra) {
    if (s->n + extra <= s->cap) return 1;
    uint32_t newcap = (s->cap < 1024) ? 1024 : s->cap;
    while (newcap < s->n + extra) newcap *= 2;
    uint16_t *nb = pulse_seq_realloc(s->buf, newcap);
    if (!nb) return 0;
    s->buf = nb; s->cap = newcap;
    return 1;
}

static void tzx19_put_half(tzx19_seq_t *s, uint8_t *first_level, int *cur_level, uint32_t ticks) {
    if (!tzx19_reserve(s, 1)) return;
    if (ticks == 0) ticks = 1;
    if (ticks > 0xFFFF) ticks = 0xFFFF;
    if (s->n == 0) *first_level = (uint8_t)*cur_level;
    s->buf[s->n++] = (uint16_t)ticks;
    *cur_level ^= 1;
}

// Развернуть один символ (rec: flags + npulses×uint16 T-states).
static void tzx19_emit_symbol(tzx19_seq_t *s, uint8_t *first_level, int *cur_level,
                              const uint8_t *rec, uint8_t npulses) {
    int pol = rec[0] & 0x03;
    if (pol == 0) *cur_level ^= 1;         // противоположный
    else if (pol == 2) *cur_level = 0;     // принудительно LOW
    else if (pol == 3) *cur_level = 1;     // принудительно HIGH
    // pol == 1: без изменений
    for (uint8_t p = 0; p < npulses; p++) {
        uint16_t ts = rec[1 + 2*p] | (rec[1 + 2*p + 1] << 8);
        if (ts == 0) break;                // терминатор
        tzx19_put_half(s, first_level, cur_level, T_STATE_TO_TICKS(ts));
    }
}

// Собрать pulse_seq из блока 0x19 (fp — сразу после 14-байтного заголовка).
static void tzx19_build(FILE *fp, tape_block_t *b, int block_idx,
                        long data_start_pos, uint32_t block_len,
                        uint16_t pause_ms, uint32_t totp, uint8_t npp, uint8_t asp,
                        uint32_t totd, uint8_t npd, uint8_t asd) {
    (void)data_start_pos;
    tzx19_seq_t s = { NULL, 0, 0 };
    int cur_level = 1;          // стартовый «текущий» уровень до первого символа.
                                // pol=0 = «противоположный текущему» -> даст LOW (0)
                                // как первый физический уровень сигнала.
    uint8_t first_level = 0;

    // ===== Пилот/синк: таблица + PRLE =====
    if (totp > 0 && npp > 0) {
        size_t rec_sz = 1 + 2 * (size_t)npp;
        uint8_t *tbl = heap_caps_malloc((size_t)asp * rec_sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!tbl) { ESP_LOGE(TAG, "  [%d] 0x19 OOM (pilot table)", block_idx); return; }
        if (fread(tbl, 1, (size_t)asp * rec_sz, fp) != (size_t)asp * rec_sz) {
            ESP_LOGW(TAG, "  [%d] 0x19 pilot table truncated (want %u)", block_idx, (unsigned)(asp * rec_sz));
            heap_caps_free(tbl); return;
        }
        // PRLE-поток: TOTP ЗАПИСЕЙ [idx(1) | count(2)] — каждая разворачивается
        // в 'count' повторов символа. (TOTP — число ЗАПИСЕЙ RLE, не символов!)
        for (uint32_t e = 0; e < totp; e++) {
            uint8_t ent[3];
            if (fread(ent, 1, 3, fp) != 3) break;
            uint8_t idx = ent[0]; uint16_t cnt = ent[1] | (ent[2] << 8);
            if (idx >= asp) idx = 0;
            const uint8_t *rec = tbl + (size_t)idx * rec_sz;
            for (uint16_t r = 0; r < cnt; r++) {
                tzx19_emit_symbol(&s, &first_level, &cur_level, rec, npp);
            }
        }
        heap_caps_free(tbl);
    }

    // ===== Данные: таблица + битовый поток =====
    if (totd > 0 && npd > 0) {
        size_t rec_sz = 1 + 2 * (size_t)npd;
        uint8_t *tbl = heap_caps_malloc((size_t)asd * rec_sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!tbl) { ESP_LOGE(TAG, "  [%d] 0x19 OOM (data table)", block_idx); goto done; }
        if (fread(tbl, 1, (size_t)asd * rec_sz, fp) != (size_t)asd * rec_sz) {
            ESP_LOGW(TAG, "  [%d] 0x19 data table truncated (want %u)", block_idx, (unsigned)(asd * rec_sz));
            heap_caps_free(tbl); goto done;
        }
        int nb = (asd <= 2) ? 1 : (asd <= 4) ? 2 : (asd <= 16) ? 4 : 8;
        uint64_t ds_bytes = ((uint64_t)nb * totd + 7) / 8;
        uint8_t *bits = heap_caps_malloc((size_t)ds_bytes + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!bits) { ESP_LOGE(TAG, "  [%d] 0x19 OOM (data bits)", block_idx); heap_caps_free(tbl); goto done; }
        if (fread(bits, 1, (size_t)ds_bytes, fp) != (size_t)ds_bytes) {
            ESP_LOGW(TAG, "  [%d] 0x19 data stream truncated (want %u)", block_idx, (unsigned)ds_bytes);
            // продолжаем с тем, что прочитали (нулевой хвост безопасен для emit)
        }
        uint64_t bitpos = 0;
        for (uint32_t symidx = 0; symidx < totd; symidx++) {
            uint32_t sym = 0;
            for (int bb = 0; bb < nb; bb++) {
                uint64_t bp = bitpos + (uint64_t)bb;
                int bitv = (bp / 8 < ds_bytes) ? ((bits[bp / 8] >> (7 - (bp & 7))) & 1) : 0;
                sym = (sym << 1) | (uint32_t)bitv;
            }
            bitpos += (uint64_t)nb;
            if (sym >= (uint32_t)asd) sym = 0;
            const uint8_t *rec = tbl + (size_t)sym * rec_sz;
            tzx19_emit_symbol(&s, &first_level, &cur_level, rec, npd);
        }
        heap_caps_free(bits);
        heap_caps_free(tbl);
    }

    // «Завершающий широкий импульс» (~998 мкс) в конце блока — как эталон
    // (Данные → завершающий импульс → пауза). Добавляем ТОЛЬКО если в блоке
    // были данные (totd > 0): для чисто пилотных фрагментов он не нужен.
    if (totd > 0) {
        tzx19_put_half(&s, &first_level, &cur_level, T_STATE_TO_TICKS(3492));
    }

done:
    if (s.n > 0) {
        b->pulse_seq             = s.buf;
        b->pulse_seq_len         = s.n;   // uint32 — без обрезки (0x19 может быть > 65535)
        b->pulse_seq_start_level = first_level;
        ESP_LOGI(TAG, "  [%d] TZX 0x19 (Generalized) BlockLen: %u, halves: %u, start=%u, "
                      "totp=%u totd=%u npp=%u asp=%u npd=%u asd=%u pause=%u ms",
                 block_idx, (unsigned)block_len, (unsigned)s.n, first_level,
                 (unsigned)totp, (unsigned)totd,
                 (unsigned)npp, (unsigned)asp, (unsigned)npd, (unsigned)asd,
                 (unsigned)pause_ms);
    } else {
        if (s.buf) heap_caps_free(s.buf);
        ESP_LOGW(TAG, "  [%d] TZX 0x19 (Generalized) empty (totp=%u totd=%u)",
                 block_idx, (unsigned)totp, (unsigned)totd);
    }
}

// ------------------------------------------------------------------
// TZX 0x18 CSW Recording.
// CSW v2: поток длительностей импульсов («сэмплов»). Данные — RLE (0x01)
// или Z-RLE (0x02, тот же RLE, дополнительно сжатый deflate/zlib).
//   RLE: байт X (1..255) => импульс длиной X сэмплов;
//        байт 0x00 => далее 4 байта LE = длина импульса (в сэмплах).
// Конвертация: ticks = samples * RMT_HZ / sampling_rate (RMT = 20 МГц).
// ВАЖНО: считаем НАКОПЛЕНИЕМ (pos_ticks = total_samples * HZ / rate), чтобы
// не копить ошибку округления при дробном «тиков на сэмпл».
// Результат — b->pulse_seq (массив полуволн, чередование уровней);
// старт = s_signal_level (полярность задаёт блок 0x2B, сам CSW её не хранит).
// ------------------------------------------------------------------
#define TZX18_RMT_HZ  (20u * 1000u * 1000u)   // тактовая RMT (см. фундамент rc42)
#define CSW_MAX_PULSES  (4u * 1024u * 1024u)  // защита от мусорных заголовков (макс импульсов)

// Собрать pulse_seq из RLE-потока (после возможного inflate).
// rle/rle_len — поток RLE-элементов; sample_rate — Гц; start_level — 0/1.
// Первый импульс "сэмплы" держит УРОВЕНЬ, затем чередование.
static void tzx18_emit_rle(tape_block_t *b, int block_idx,
                           const uint8_t *rle, uint32_t rle_len,
                           uint32_t sample_rate, uint8_t start_level,
                           uint32_t pulse_count) {
    tzx19_seq_t s = { NULL, 0, 0 };
    uint8_t first_level = start_level;
    uint64_t total_samples = 0;        // накопленное число сэмплов (для точности)
    uint32_t pulses = 0;
    uint32_t i = 0;
    // Граница по Pulse Count из заголовка: сколько импульсов ЖДАТЬ.
    // (pulse_count == 0 -> без ограничения, читаем до конца буфера.)
    uint32_t max_pulses = pulse_count ? pulse_count : CSW_MAX_PULSES;
    if (max_pulses > CSW_MAX_PULSES) max_pulses = CSW_MAX_PULSES;

    while (i < rle_len && pulses < max_pulses) {
        uint32_t run;
        if (rle[i] == 0x00) {
            if (i + 4 >= rle_len) break;
            run = (uint32_t)rle[i + 1] | ((uint32_t)rle[i + 2] << 8) |
                  ((uint32_t)rle[i + 3] << 16) | ((uint32_t)rle[i + 4] << 24);
            i += 5;
        } else {
            run = rle[i];
            i += 1;
        }
        if (run == 0) continue;
        total_samples += run;
        // ticks до конца этого импульса (накоплением — без дрейфа)
        uint64_t abs_ticks = (total_samples * (uint64_t)TZX18_RMT_HZ) / sample_rate;
        uint64_t prev_ticks = ((total_samples - run) * (uint64_t)TZX18_RMT_HZ) / sample_rate;
        uint64_t dur = abs_ticks - prev_ticks;
        if (dur == 0) dur = 1;
        // Импульс = ОДНА логическая полуволна (уровень определяется чётностью
        // индекса в pulse_seq; start задаёт first_level). Короткий (<=65535)
        // -> одиночная [dur]. Длинный -> [65535,1] x k + [rest]: пары сегмента с
        // микро-1 (как put_half) держат уровень, а НЕЧЁТНОЕ итоговое число
        // полуволн сохраняет чередование (следующий импульс — противоположный).
        if (dur <= 0xFFFF) {
            if (!tzx19_reserve(&s, 1)) break;
            s.buf[s.n++] = (uint16_t)dur;
        } else {
            while (dur > 0xFFFF) {
                if (!tzx19_reserve(&s, 2)) break;
                s.buf[s.n++] = 0xFFFF;
                s.buf[s.n++] = 1;
                dur -= 0xFFFF;
            }
            if (!tzx19_reserve(&s, 1)) break;
            s.buf[s.n++] = (uint16_t)dur;
        }
        pulses++;
    }

    if (s.n > 0) {
        b->pulse_seq            = s.buf;
        b->pulse_seq_len        = s.n;
        b->pulse_seq_start_level = first_level;
        ESP_LOGI(TAG, "  [%d] 0x18 (CSW) halves=%u pulses=%u rate=%u start=%u",
                 block_idx, (unsigned)s.n, (unsigned)pulses,
                 (unsigned)sample_rate, first_level);
    } else {
        if (s.buf) heap_caps_free(s.buf);
        ESP_LOGW(TAG, "  [%d] 0x18 (CSW) produced no pulses", block_idx);
    }
}

static void tzx18_build(FILE *fp, tape_block_t *b, int block_idx,
                        long data_start_pos, uint32_t block_len,
                        uint32_t sample_rate, uint8_t comp_type, uint32_t pulse_count) {
    const uint32_t data_len = (block_len >= 0x0E) ? (block_len - 0x0E) : 0;

    if (sample_rate == 0 || data_len == 0) {
        ESP_LOGW(TAG, "  [%d] 0x18 empty/invalid (rate=%u dataLen=%u)", block_idx,
                 (unsigned)sample_rate, (unsigned)data_len);
        return;
    }

    // Сырые CSW-данные (PSRAM).
    uint8_t *raw = heap_caps_malloc(data_len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!raw) { ESP_LOGE(TAG, "  [%d] 0x18 OOM (raw %u)", block_idx, (unsigned)data_len); return; }
    if (fread(raw, 1, data_len, fp) != data_len) {
        ESP_LOGW(TAG, "  [%d] 0x18 raw truncated (want %u)", block_idx, (unsigned)data_len);
    }

    const uint8_t *rle = raw;
    uint32_t rle_len = data_len;
    uint8_t *inflated = NULL;

    if (comp_type == 0x02) {   // Z-RLE: сначала inflate
        // Верхняя оценка распакованного RLE: pulse_count*5 + запас.
        // out_cap может не хватить (MZ_BUF_ERROR) -> retry с удвоением.
        uint32_t out_cap = (pulse_count ? pulse_count * 5u : 0u) + 16384u;
        int zr = -1;
        for (int attempt = 0; attempt < 5; attempt++) {
            inflated = heap_caps_malloc(out_cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (!inflated) {
                ESP_LOGE(TAG, "  [%d] 0x18 OOM (inflate %u)", block_idx, (unsigned)out_cap);
                break;
            }
            tape_mz_ulong out_len = out_cap;
            zr = tape_mz_uncompress(inflated, &out_len, raw, (tape_mz_ulong)data_len);
            if (zr == 0) {   // MZ_OK
                rle = inflated;
                rle_len = (uint32_t)out_len;
                ESP_LOGI(TAG, "  [%d] 0x18 Z-RLE inflated %u -> %u bytes (cap %u)",
                         block_idx, (unsigned)data_len, (unsigned)rle_len, (unsigned)out_cap);
                break;
            }
            // MZ_BUF_ERROR (-5): мало места -> удвоить и повторить.
            heap_caps_free(inflated); inflated = NULL;
            if (out_cap >= (16u * 1024u * 1024u)) break;   // предохранитель 16 МБ
            out_cap *= 2;
        }
        if (!inflated) {
            ESP_LOGW(TAG, "  [%d] 0x18 Z-RLE inflate failed (rc=%d)", block_idx, zr);
            heap_caps_free(raw);
            return;
        }
    } else if (comp_type == 0x00 || comp_type != 0x01) {
        // 0x00 (без сжатия) или неизвестный тип — не поддерживаем (лучше
        // явно пропустить, чем играть мусор).
        ESP_LOGW(TAG, "  [%d] 0x18 unsupported compression 0x%02X — skip", block_idx, comp_type);
        heap_caps_free(raw);
        return;
    }

    tzx18_emit_rle(b, block_idx, rle, rle_len, sample_rate,
                   (uint8_t)(s_signal_level & 1), pulse_count);

    if (inflated) heap_caps_free(inflated);
    heap_caps_free(raw);
}

static int tzx_open(const char *path, tape_info_t *info, tape_systems_t sys) {
    (void)sys;   // TZX — кросс-платформенный; в v1.0.0 играем ZX-блоки.

    if (!path || !info) return -1;

    // Освобождаем pulse_seq/call_offsets от предыдущего разбора (info может
    // переиспользоваться). Иначе — утечка PSRAM (блоки 0x13/0x26).
    if (info->count > 0) {
        for (int i = 0; i < TAPE_MAX_BLOCKS; i++) {
            if (info->blocks[i].pulse_seq) {
                heap_caps_free(info->blocks[i].pulse_seq);
                info->blocks[i].pulse_seq = NULL;
            }
            if (info->blocks[i].call_offsets) {
                heap_caps_free(info->blocks[i].call_offsets);
                info->blocks[i].call_offsets = NULL;
            }
            if (info->blocks[i].select_offsets) {
                heap_caps_free(info->blocks[i].select_offsets);
                info->blocks[i].select_offsets = NULL;
            }
            if (info->blocks[i].select_names) {
                heap_caps_free(info->blocks[i].select_names);
                info->blocks[i].select_names = NULL;
            }
        }
    }

    memset(info, 0, sizeof(tape_info_t));
    snprintf(info->path, TAPE_PATH_MAX, "%s", path);

    // Сбросить «сквозной» уровень сигнала (иначе файл без 0x2B унаследует
    // полярность предыдущего файла → 0x18/CSW может пойти вверх ногами).
    s_signal_level = 0;

    FILE *fp = fopen(path, "rb");
    if (!fp) {
        ESP_LOGE(TAG, "fopen failed: %s", path);
        return -1;
    }

    // Проверка сигнатуры ZXTape! (8 байт) + версия (2 байта)
    char sig[10];
    if (fread(sig, 1, 10, fp) != 10 || memcmp(sig, "ZXTape!\x1A", 8) != 0) {
        ESP_LOGE(TAG, "Not a valid TZX file (bad signature)");
        fclose(fp);
        return -1;
    }

    int block_idx = 0;
    uint8_t id;

    while (fread(&id, 1, 1, fp) == 1 && block_idx < TAPE_MAX_BLOCKS) {
        long block_start = ftell(fp) - 1;

        tape_block_t *b = &info->blocks[block_idx];
        memset(b, 0, sizeof(tape_block_t));
        b->step = TAPE_STEP_PLAY;   // по умолчанию — звуковой блок
        b->tzx_id = id;             // исходный TZX-ID (для UI-подписей)

        // === УПРАВЛЯЮЩИЕ БЛОКИ (становятся шагами навигации) ===
        if (id == 0x21) {   // Group Start → трек
            uint8_t nlen = 0;
            if (fread(&nlen, 1, 1, fp) != 1) break;
            b->step = TAPE_STEP_GROUP_START;
            // Ограничиваем имя размером буфера (nlen может быть больше).
            uint8_t copy = (nlen < (TAPE_NAME_MAX - 1)) ? nlen : (TAPE_NAME_MAX - 1);
            size_t rd = 0;
            if (copy > 0) rd = fread(b->meta.name, 1, copy, fp);
            b->meta.name[rd] = '\0';
            // Дочитать остаток имени, если оно длиннее буфера.
            if (nlen > copy && fseek(fp, (long)(nlen - copy), SEEK_CUR) != 0) break;
            ESP_LOGI(TAG, "  [TRACK] 0x21 Group Start name='%s'", b->meta.name);
            block_idx++;
            continue;
        }
        else if (id == 0x22) {   // Group End
            b->step = TAPE_STEP_GROUP_END;
            ESP_LOGI(TAG, "  [TRACK] 0x22 Group End");
            block_idx++;
            continue;
        }
        else if (id == 0x24) {   // Loop Start
            uint8_t nb[2]; uint16_t reps = 0;
            if (fread(nb, 1, 2, fp) == 2) reps = nb[0] | (nb[1] << 8);
            b->step = TAPE_STEP_LOOP_START;
            b->loop_count = reps;
            ESP_LOGI(TAG, "  [LOOP] 0x24 Loop Start reps=%u", reps);
            block_idx++;
            continue;
        }
        else if (id == 0x25) {   // Loop End
            b->step = TAPE_STEP_LOOP_END;
            ESP_LOGI(TAG, "  [LOOP] 0x25 Loop End");
            block_idx++;
            continue;
        }
        else if (id == 0x23) {   // Jump to Block
            uint8_t jb[2]; int16_t off = 0;
            if (fread(jb, 1, 2, fp) == 2) off = (int16_t)(jb[0] | (jb[1] << 8));
            b->step = TAPE_STEP_JUMP;
            b->jump_offset = off;
            ESP_LOGI(TAG, "  [JUMP] 0x23 Jump offset=%d", (int)off);
            block_idx++;
            continue;
        }
        // === ПРОЧИЕ СЛУЖЕБНЫЕ БЛОКИ (создаём блок-ЗАГЛУШКУ TAPE_STEP_IGNORE) ===
        // ВАЖНО: индексы блоков должны совпадать с TZX-нумерацией (offset'ы
        // 0x26/0x28 считают ВСЕ блоки, включая служебные). Плеер их проматывает.
        else if (id == 0x30) {
            // Text: len(1) + текст. Читаем текст в meta.name (для UI: "[ <текст> ]").
            uint8_t len;
            if (fread(&len, 1, 1, fp) == 1) {
                uint8_t copy = (len < (TAPE_NAME_MAX - 1)) ? len : (TAPE_NAME_MAX - 1);
                if (copy > 0) fread(b->meta.name, 1, copy, fp);
                b->meta.name[copy] = '\0';
                if (len > copy) fseek(fp, (long)(len - copy), SEEK_CUR);
                // убрать концевые пробелы
                for (int k = (int)copy - 1; k >= 0 && b->meta.name[k] == ' '; k--) b->meta.name[k] = '\0';
            }
            b->step = TAPE_STEP_IGNORE;
            ESP_LOGI(TAG, "  [%d] 0x30 Text '%s' (ignore)", block_idx, b->meta.name);
            block_idx++;
            continue;
        }
        else if (id == 0x31) { uint8_t len; if (fread(&len, 1, 1, fp) == 1) fseek(fp, len, SEEK_CUR); b->step = TAPE_STEP_IGNORE; ESP_LOGI(TAG, "  [%d] 0x31 (ignore)", block_idx); block_idx++; continue; }
        else if (id == 0x32) {
            uint8_t len_b[2];
            if (fread(len_b, 1, 2, fp) == 2) fseek(fp, len_b[0] | (len_b[1] << 8), SEEK_CUR);
            b->step = TAPE_STEP_IGNORE;
            ESP_LOGI(TAG, "  [%d] 0x32 Archive Info (ignore)", block_idx);
            block_idx++;
            continue;
        }
        else if (id == 0x33) { uint8_t num; if (fread(&num, 1, 1, fp) == 1) fseek(fp, num * 3, SEEK_CUR); b->step = TAPE_STEP_IGNORE; ESP_LOGI(TAG, "  [%d] 0x33 Hardware (ignore)", block_idx); block_idx++; continue; }
        else if (id == 0x35) {   // Custom Info: 16 байт ID + Length(4 LE) + body
            uint8_t custom[20];
            if (fread(custom, 1, 20, fp) == 20) {
                uint32_t len = custom[16] | (custom[17] << 8) | ((uint32_t)custom[18] << 16) | ((uint32_t)custom[19] << 24);
                fseek(fp, len, SEEK_CUR);
            }
            b->step = TAPE_STEP_IGNORE; ESP_LOGI(TAG, "  [%d] 0x35 Custom Info (ignore)", block_idx); block_idx++; continue;
        }
        else if (id == 0x5A) {   // Glue Block: «эхо» заголовка склеенного TZX (тело 9 байт)
            // Структура: "XTape!" + 0x1A + major + minor = 9 байт. Пропускаем.
            // Как Spectaculator — элемент TOC как метаданные («[ Merged TZX File ]»),
            // в нумерации блоков УЧАСТВУЕТ (offset'ы 0x23/0x26/0x28).
            fseek(fp, 9, SEEK_CUR);
            b->step = TAPE_STEP_IGNORE;
            ESP_LOGI(TAG, "  [%d] 0x5A Glue (Merged TZX File, ignore)", block_idx);
            block_idx++;
            continue;
        }

        if (id == 0x10) { // === Standard Speed Data ===
            uint8_t hdr[4]; if (fread(hdr, 1, 4, fp) != 4) break;
            uint16_t pause_ms = hdr[0] | (hdr[1] << 8);
            uint16_t data_len = hdr[2] | (hdr[3] << 8);

            if (data_len < 2) { ESP_LOGW(TAG, "  [%d] 0x10 bad data_len=%u, skip", block_idx, data_len); break; }

            b->pause_ms_after = pause_ms;
            long flag_pos = ftell(fp);
            uint8_t flag; if (fread(&flag, 1, 1, fp) != 1) break;
            b->payload_offset = ftell(fp);
            b->payload_length = data_len - 2;
            b->flag_byte = flag;
            b->has_flag  = true;
            b->used_bits = 8;

            if (flag == 0x00 && data_len >= 19) {
                b->meta.kind = TAPE_BLOCK_HDR;
                uint8_t zx_hdr[19]; fseek(fp, flag_pos, SEEK_SET); if (fread(zx_hdr, 1, 19, fp) != 19) break;
                parse_zx_header(b, zx_hdr);
                b->timing.pilot_pulses = 4032;
            } else {
                b->meta.kind = TAPE_BLOCK_DAT;
                b->meta.length = b->payload_length;   // для UI: "Normal Data Block (N bytes)"
                b->timing.pilot_pulses = 1612;
            }
            b->timing.pilot_len = 12388;
            b->timing.sync1_len = 3811;
            b->timing.sync2_len = 4200;
            b->timing.bit0_len  = 4885;
            b->timing.bit1_len  = 9771;
            
            fseek(fp, flag_pos + data_len, SEEK_SET);
            ESP_LOGI(TAG, "  [%d] TZX 0x10 (Std) %s, Len: %d", block_idx, (b->meta.kind == TAPE_BLOCK_HDR) ? b->meta.name : "DAT", b->payload_length);

        } else if (id == 0x11) { // === Turbo Speed Data ===
            uint8_t hdr[18]; if (fread(hdr, 1, 18, fp) != 18) break;
            uint16_t pilot_len    = hdr[0] | (hdr[1] << 8);
            uint16_t sync1        = hdr[2] | (hdr[3] << 8);
            uint16_t sync2        = hdr[4] | (hdr[5] << 8);
            uint16_t bit0         = hdr[6] | (hdr[7] << 8);
            uint16_t bit1         = hdr[8] | (hdr[9] << 8);
            uint16_t pilot_pulses = hdr[10] | (hdr[11] << 8);
            uint16_t pause_ms     = hdr[13] | (hdr[14] << 8);
            uint32_t data_len     = hdr[15] | (hdr[16] << 8) | (hdr[17] << 16);

            if (data_len < 2) { ESP_LOGW(TAG, "  [%d] 0x11 bad data_len=%u, skip", block_idx, (unsigned)data_len); break; }

            b->pause_ms_after = pause_ms;
            long flag_pos = ftell(fp);
            uint8_t flag; if (fread(&flag, 1, 1, fp) != 1) break;
            b->payload_offset = ftell(fp);
            b->payload_length = data_len - 2;
            b->flag_byte = flag;
            b->has_flag  = true;
            b->used_bits = 8;
            
            if (flag == 0x00 && data_len >= 19) {
                b->meta.kind = TAPE_BLOCK_HDR;
                uint8_t zx_hdr[19]; fseek(fp, flag_pos, SEEK_SET); if (fread(zx_hdr, 1, 19, fp) != 19) break;
                parse_zx_header(b, zx_hdr);
            } else {
                b->meta.kind = TAPE_BLOCK_DAT;
                b->meta.length = b->payload_length;   // для UI: "Turbo Loading Data Block (N bytes)"
            }
            
            b->timing.pilot_pulses = pilot_pulses;
            b->timing.pilot_len    = T_STATE_TO_TICKS(pilot_len);
            b->timing.sync1_len    = T_STATE_TO_TICKS(sync1);
            b->timing.sync2_len    = T_STATE_TO_TICKS(sync2);
            b->timing.bit0_len     = T_STATE_TO_TICKS(bit0);
            b->timing.bit1_len     = T_STATE_TO_TICKS(bit1);
            
            fseek(fp, flag_pos + data_len, SEEK_SET);
            ESP_LOGI(TAG, "  [%d] TZX 0x11 (Turbo) %s, Len: %d", block_idx, (b->meta.kind == TAPE_BLOCK_HDR) ? b->meta.name : "DAT", b->payload_length);

        } else if (id == 0x12) { // === Pure Tone ===
            uint8_t hdr[4]; if (fread(hdr, 1, 4, fp) != 4) break;
            uint16_t pulse_len  = hdr[0] | (hdr[1] << 8);
            uint16_t num_pulses = hdr[2] | (hdr[3] << 8);
            
            b->meta.kind = TAPE_BLOCK_DAT;
            b->meta.length = num_pulses;          // для UI: "Pure Tone (N pulses)"
            b->payload_length = 0;                // данных нет — только импульсы
            // В TZX NumberOfPulses = число ПОЛУВОЛН. Один symbol_word в энкодере
            // = LOW+HIGH = 2 полуволны. Поэтому делим на 2 (см. грабли «полуволны, не пары»).
            b->timing.pilot_pulses = num_pulses / 2;
            b->timing.pilot_len    = T_STATE_TO_TICKS(pulse_len);
            
            // Диагностика: оценка длительности тона для сверки на железе.
            // ticks = 2 * symbol_count * pilot_len (тики RMT @ 20 МГц); мкс = ticks / 20.
            {
                uint64_t ticks = (uint64_t)b->timing.pilot_pulses * 2 * b->timing.pilot_len;
                ESP_LOGI(TAG, "  [%d] TZX 0x12 (Pure Tone) %u half-pulses (%u sym), len %u ts, ~%llu us",
                         block_idx, num_pulses, b->timing.pilot_pulses, pulse_len, ticks / 20);
            }

        } else if (id == 0x13) { // === Pulse Sequence ===
            uint8_t num_pulses; if (fread(&num_pulses, 1, 1, fp) != 1) break;
            b->meta.kind = TAPE_BLOCK_DAT;
            b->meta.length = num_pulses;          // для UI: "Sequence Of Pulses (N pulses)"
            b->payload_length = 0;                // данных нет — только импульсы

            // Полная поддержка: читаем массив уникальных длительностей импульсов.
            if (num_pulses > 0) {
                uint16_t *seq = pulse_seq_alloc(num_pulses);
                if (!seq) {
                    ESP_LOGE(TAG, "  [%d] TZX 0x13 OOM (%u pulses)", block_idx, num_pulses);
                    fseek(fp, num_pulses * 2, SEEK_CUR);
                } else {
                    for (uint16_t i = 0; i < num_pulses; i++) {
                        uint8_t p[2];
                        if (fread(p, 1, 2, fp) != 2) { seq[i] = 0; continue; }
                        uint16_t ts = p[0] | (p[1] << 8);
                        seq[i] = T_STATE_TO_TICKS(ts);
                    }
                    b->pulse_seq     = seq;
                    b->pulse_seq_len = num_pulses;
                    ESP_LOGI(TAG, "  [%d] TZX 0x13 (Pulse Seq) %u pulses: %u %u (%u %u ts)",
                             block_idx, num_pulses,
                             num_pulses > 0 ? seq[0] : 0,
                             num_pulses > 1 ? seq[1] : 0,
                             num_pulses > 0 ? (unsigned)((uint32_t)seq[0] * 855 / 4886) : 0,
                             num_pulses > 1 ? (unsigned)((uint32_t)seq[1] * 855 / 4886) : 0);
                }
            } else {
                ESP_LOGI(TAG, "  [%d] TZX 0x13 (Pulse Seq) 0 pulses", block_idx);
            }
        
        } else if (id == 0x14) { // === Pure Data ===
            uint8_t hdr[10]; if (fread(hdr, 1, 10, fp) != 10) break;
            
            uint16_t bit0_tstates = hdr[0] | (hdr[1] << 8);
            uint16_t bit1_tstates = hdr[2] | (hdr[3] << 8);
            uint8_t  used_bits    = hdr[4]; // Сколько бит валидно в последнем байте!
            uint16_t pause_ms     = hdr[5] | (hdr[6] << 8);
            uint32_t data_len     = hdr[7] | (hdr[8] << 8) | (hdr[9] << 16);

            // data_len == 0 допустим (пустой блок), но проверим, что не уходим за границы
            long data_pos = ftell(fp);
            fseek(fp, 0, SEEK_END);
            long file_end = ftell(fp);
            fseek(fp, data_pos, SEEK_SET);
            if (data_len > (uint32_t)(file_end - data_pos)) {
                ESP_LOGW(TAG, "  [%d] 0x14 data_len=%u > остатка файла (%ld), обрезаю",
                         block_idx, (unsigned)data_len, file_end - data_pos);
                data_len = (uint32_t)(file_end - data_pos);
            }

            b->meta.kind = TAPE_BLOCK_DAT;
            b->meta.length = data_len;  // UI: "Pure Data Block (N bytes)"
            b->pause_ms_after = pause_ms;
            b->payload_offset = ftell(fp);
            b->payload_length = data_len;

            // Pure Data (0x14) идёт БЕЗ flag-байта и БЕЗ checksum
            b->has_flag  = false;
            b->flag_byte = 0xFF;   // (не используется при has_flag=false)
            b->used_bits = (used_bits == 0) ? 8 : used_bits;   // число валидных бит

            b->timing.pilot_pulses = 0;
            b->timing.pilot_len    = 0;
            b->timing.sync1_len    = 0;
            b->timing.sync2_len    = 0;
            
            b->timing.bit0_len     = T_STATE_TO_TICKS(bit0_tstates);
            b->timing.bit1_len     = T_STATE_TO_TICKS(bit1_tstates);
            
            fseek(fp, data_len, SEEK_CUR);
            ESP_LOGI(TAG, "  [%d] TZX 0x14 (Pure Data) %u bytes, UsedBits: %u", 
                     block_idx, (unsigned)data_len, b->used_bits);

        } else if (id == 0x15) { // === Direct Recording ===
            // Структура: T-states per sample (2), Pause (2), UsedBits (1),
            //            DataLen (3), Data (N).
            // Каждый БИТ данных задаёт УРОВЕНЬ линии на 'T-states per sample'.
            // НЕ строим pulse_seq (память ×16!) — энкодер обрабатывает биты
            // напрямую как direct-уровни (payload предзагружается в PSRAM).
            uint8_t hdr[8]; if (fread(hdr, 1, 8, fp) != 8) break;
            uint16_t sample_ts = hdr[0] | (hdr[1] << 8);
            uint16_t pause_ms  = hdr[2] | (hdr[3] << 8);
            uint8_t  used_bits = hdr[4];
            uint32_t data_len  = hdr[5] | (hdr[6] << 8) | (hdr[7] << 16);

            b->meta.kind = TAPE_BLOCK_DAT;
            b->meta.length = data_len;  // UI: "Direct Recording (N bytes)"
            b->pause_ms_after = pause_ms;
            b->payload_offset = ftell(fp);
            b->payload_length = data_len;
            b->has_flag  = false;
            b->flag_byte = 0xFF;
            b->used_bits = (used_bits == 0) ? 8 : used_bits;
            b->direct    = 1;
            b->timing.pilot_pulses = 0;
            b->timing.pilot_len    = 0;
            b->timing.sync1_len    = 0;
            b->timing.sync2_len    = 0;
            b->timing.bit0_len     = T_STATE_TO_TICKS(sample_ts);
            b->timing.bit1_len     = b->timing.bit0_len;   // direct: один и тот же

            fseek(fp, data_len, SEEK_CUR);
            ESP_LOGI(TAG, "  [%d] TZX 0x15 (Direct Rec) %u bytes, %u ts/sample, used_bits=%u",
                     block_idx, (unsigned)data_len, sample_ts, b->used_bits);

        } else if (id == 0x19) { // === Generalized Data Block ===
            uint8_t g_hdr[4]; if (fread(g_hdr, 1, 4, fp) != 4) break;
            uint32_t block_len = g_hdr[0] | (g_hdr[1] << 8) | (g_hdr[2] << 16) | (g_hdr[3] << 24);
            long data_start_pos = ftell(fp);

            // --- Заголовок ---
            uint8_t h[14];
            if (fread(h, 1, 14, fp) != 14) break;
            uint16_t pause_ms = h[0] | (h[1] << 8);
            uint32_t totp = h[2] | (h[3] << 8) | (h[4] << 16) | ((uint32_t)h[5] << 24);
            uint8_t  npp  = h[6];                    // макс импульсов в пилот-символе
            uint8_t  asp  = h[7] ? h[7] : 256;       // записей в таблице пилота
            uint32_t totd = h[8] | (h[9] << 8) | (h[10] << 16) | ((uint32_t)h[11] << 24);
            uint8_t  npd  = h[12];                   // макс импульсов в data-символе
            uint8_t  asd  = h[13] ? h[13] : 256;     // записей в таблице данных

            b->meta.kind = TAPE_BLOCK_DAT;
            b->meta.length = block_len;  // UI: "Generalized Data Block (N bytes)"
            b->pause_ms_after = pause_ms;
            b->payload_length = 0;

            tzx19_build(fp, b, block_idx, data_start_pos, block_len,
                        pause_ms, totp, npp, asp, totd, npd, asd);

            // Позиция указателя — строго на конец блока.
            // ЛОГ РАСХОЖДЕНИЯ: сколько байт реально прочитал разбор vs block_len.
            // Если != -> структура блока разобрана неверно (важно для битых файлов).
            {
                long consumed = ftell(fp) - data_start_pos;
                if (consumed != (long)block_len) {
                    ESP_LOGW(TAG, "  [%d] 0x19 position drift: read %ld, expected %u (block_len)",
                             block_idx, consumed, (unsigned)block_len);
                }
            }
            fseek(fp, data_start_pos + block_len, SEEK_SET);

        } else if (id == 0x20) { // === Pause ===
            uint8_t hdr[2]; if (fread(hdr, 1, 2, fp) != 2) break;
            uint16_t pause_ms = hdr[0] | (hdr[1] << 8);

            b->meta.kind = TAPE_BLOCK_DAT;
            b->meta.length = pause_ms;   // UI: "[ Pause N ms ]"
            b->payload_length = 0;
            b->pause_ms_after = pause_ms;
            // pause=0: спецификация TZX — «остановить ленту» (стоп-мотор).
            // Реализуем как блок-шаг PAUSE (плеер уходит в TAPE_STATE_PAUSED).
            if (pause_ms == 0) {
                b->step = TAPE_STEP_PAUSE;
                ESP_LOGI(TAG, "  [%d] TZX 0x20 (Pause) = СТОП-МОТОР (pause=0)", block_idx);
            } else {
                ESP_LOGI(TAG, "  [%d] TZX 0x20 (Pause) %u ms", block_idx, pause_ms);
            }

        } else if (id == 0x2B) { // === Set Signal Level ===
            // Формат TZX: block_len(4 байта LE) + signal_level(1 байт).
            uint8_t h[4]; if (fread(h, 1, 4, fp) != 4) break;
            uint32_t blen = h[0] | (h[1] << 8) | (h[2] << 16) | ((uint32_t)h[3] << 24);
            uint8_t lv = 0;
            fread(&lv, 1, 1, fp);                // signal level (0/1)
            // Дочитать тело, если длина больше 1 (на будущее).
            if (blen > 1) fseek(fp, (long)(blen - 1), SEEK_CUR);
            s_signal_level = lv & 1;
            b->signal_level = s_signal_level;    // для UI: "Set Signal Level (High/Low)"
            b->step = TAPE_STEP_IGNORE;          // заглушка (сохраняем индексы TZX)
            ESP_LOGI(TAG, "  [%d] TZX 0x2B (Set Signal Level) level=%d (len=%u)",
                     block_idx, s_signal_level, (unsigned)blen);
            block_idx++;
            continue;

        } else if (id == 0x18) { // === CSW Recording ===
            uint8_t c_hdr[4]; if (fread(c_hdr, 1, 4, fp) != 4) break;
            uint32_t c_len = c_hdr[0] | (c_hdr[1] << 8) | (c_hdr[2] << 16) | (c_hdr[3] << 24);
            long c_start = ftell(fp);

            uint8_t ch[10];
            if (fread(ch, 1, 10, fp) != 10) break;
            uint16_t pause_ms = ch[0] | (ch[1] << 8);
            uint32_t rate = (uint32_t)ch[2] | ((uint32_t)ch[3] << 8) | ((uint32_t)ch[4] << 16);
            uint8_t comp = ch[5];
            uint32_t pulse_count = (uint32_t)ch[6] | ((uint32_t)ch[7] << 8) |
                                   ((uint32_t)ch[8] << 16) | ((uint32_t)ch[9] << 24);

            b->meta.kind = TAPE_BLOCK_DAT;
            b->meta.length = c_len;  // UI: "CSW Recording (N bytes)"
            b->payload_length = 0;
            b->pause_ms_after = pause_ms;

            tzx18_build(fp, b, block_idx, c_start, c_len, rate, comp, pulse_count);

            // Позиция — строго на конец блока (защита от битого block_len).
            long c_end = c_start + (long)c_len;
            if (c_end < 0 || (info->file_size && c_end > (long)info->file_size)) {
                ESP_LOGW(TAG, "  [%d] 0x18 bad block_len %u -> abort parse", block_idx, (unsigned)c_len);
                block_idx++;
                break;
            }
            fseek(fp, c_end, SEEK_SET);

        } else if (id == 0x26) { // === Call Sequence ===
            // Формат: num(2 байта LE) + num×(int16 LE) смещений (в БЛОКАХ,
            // relative к этому блоку).
            uint8_t nh[2]; if (fread(nh, 1, 2, fp) != 2) break;
            uint16_t num = nh[0] | (nh[1] << 8);
            b->step = TAPE_STEP_CALL;
            b->call_count = num;
            b->call_offsets = NULL;
            if (num > 0) {
                int16_t *off = heap_caps_malloc((size_t)num * sizeof(int16_t),
                                                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                if (!off) {
                    ESP_LOGE(TAG, "  [%d] 0x26 Call OOM (%u offsets)", block_idx, num);
                    if (fseek(fp, (long)num * 2, SEEK_CUR) != 0) break;
                } else {
                    for (uint16_t i = 0; i < num; i++) {
                        uint8_t ob[2];
                        if (fread(ob, 1, 2, fp) != 2) { off[i] = 0; continue; }
                        off[i] = (int16_t)(ob[0] | (ob[1] << 8));
                    }
                    b->call_offsets = off;
                }
            }
            ESP_LOGI(TAG, "  [%d] TZX 0x26 (Call) N=%u", block_idx, num);
            block_idx++;
            continue;

        } else if (id == 0x27) { // === Return ===
            b->step = TAPE_STEP_RETURN;
            ESP_LOGI(TAG, "  [%d] TZX 0x27 (Return)", block_idx);
            block_idx++;
            continue;

        } else {
            // === СТРОГИЙ ПОБАЙТОВЫЙ ПРОПУСК РЕДКИХ СЛУЖЕБНЫХ БЛОКОВ ===
            uint32_t skip_len = 0;
            if (id == 0x28) {   // Select: block_len(2) + N + N×(offset int16 + len + текст)
                uint8_t sh[2];
                uint32_t blen = 0;
                if (fread(sh, 1, 2, fp) == 2) blen = sh[0] | (sh[1] << 8);
                long s_start = ftell(fp);

                uint8_t n = 0;
                if (fread(&n, 1, 1, fp) != 1) { b->step = TAPE_STEP_IGNORE; block_idx++; continue; }

                b->step = TAPE_STEP_SELECT;
                b->select_count = n;
                b->select_offsets = NULL;
                b->select_names = NULL;

                if (n > 0) {
                    int16_t *offs = heap_caps_malloc((size_t)n * sizeof(int16_t),
                                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                    char *names = heap_caps_calloc((size_t)n, TAPE_NAME_MAX,
                                                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                    if (!offs || !names) {
                        ESP_LOGE(TAG, "  [%d] 0x28 Select OOM (N=%u)", block_idx, n);
                        if (offs) heap_caps_free(offs);
                        if (names) heap_caps_free(names);
                    } else {
                        for (uint16_t i = 0; i < n; i++) {
                            uint8_t ob[2];
                            if (fread(ob, 1, 2, fp) != 2) { offs[i] = 0; break; }
                            offs[i] = (int16_t)(ob[0] | (ob[1] << 8));
                            uint8_t l = 0;
                            if (fread(&l, 1, 1, fp) != 1) break;
                            uint8_t copy = (l < (TAPE_NAME_MAX - 1)) ? l : (TAPE_NAME_MAX - 1);
                            char *dst = names + (size_t)i * TAPE_NAME_MAX;
                            if (copy > 0) fread(dst, 1, copy, fp);
                            dst[copy] = '\0';
                            if (l > copy) fseek(fp, (long)(l - copy), SEEK_CUR);
                            // обрезать концевые пробелы
                            for (int k = (int)copy - 1; k >= 0 && dst[k] == ' '; k--) dst[k] = '\0';
                        }
                        b->select_offsets = offs;
                        b->select_names = names;
                    }
                }
                ESP_LOGI(TAG, "  [%d] 0x28 Select N=%u", block_idx, n);
                for (uint16_t i = 0; i < n && i < 8; i++) {
                    if (b->select_names)
                        ESP_LOGI(TAG, "       select[%u] offset=%d name='%s'", i,
                                 (int)b->select_offsets[i], b->select_names + (size_t)i * TAPE_NAME_MAX);
                }
                // Позиция — строго на конец блока (защита от битого block_len).
                long s_end = s_start + (long)blen;
                if (s_end < 0 || (info->file_size && s_end > (long)info->file_size)) {
                    ESP_LOGW(TAG, "  [%d] 0x28 bad block_len %u -> abort parse", block_idx, (unsigned)blen);
                    block_idx++;
                    break;
                }
                fseek(fp, s_end, SEEK_SET);
                block_idx++;
                continue;
            }
            else if (id == 0x2A) {   // Stop tape if 48K: block_len(4) + тело(len)
                uint8_t h[4]; if (fread(h, 1, 4, fp) == 4) {
                    uint32_t blen = h[0] | (h[1] << 8) | (h[2] << 16) | ((uint32_t)h[3] << 24);
                    skip_len = blen;
                }
                b->step = TAPE_STEP_IGNORE;
                ESP_LOGI(TAG, "  [%d] 0x2A Stop-if-48K (ignore)", block_idx);
                block_idx++;
                fseek(fp, skip_len, SEEK_CUR);
                continue;
            }
            else {
                // Неизвестный/чужой блок (напр. C64 0x16/0x17, Katascan 0x2C,
                // зарезервированные). Размер тела неизвестен -> безопасно
                // ЗАВЕРШАЕМ разбор (уже разобранные блоки сохраняются). Это НЕ
                // ошибка: файл может содержать блоки иных систем.
                ESP_LOGW(TAG, "  [END] Unhandled TZX block 0x%02X at offset %ld — truncate (keep %d parsed)",
                         id, block_start, block_idx);
                break;
            }

            fseek(fp, skip_len, SEEK_CUR);
            ESP_LOGI(TAG, "  [SKIP] Linear skipped rare block 0x%02X, payload: %u bytes", id, (unsigned)skip_len);
            continue; // Пропускаем без инкремента block_idx
        }

        block_idx++;
    }

    if (block_idx >= TAPE_MAX_BLOCKS) {
        ESP_LOGW(TAG, "Достигнут лимит TAPE_MAX_BLOCKS (%d) — остаток файла не разобран!", TAPE_MAX_BLOCKS);
    }

    fclose(fp);
    info->count = block_idx;
    ESP_LOGI(TAG, "Successfully filtered and parsed %d active TZX blocks", info->count);
    return 0;
}

static const tape_source_t s_tzx_source = {
    .name = "TZX",
    .ext  = ".tzx",
    .systems = TAPE_SYS_ZX,   // v1.0.0: TZX играем в ZX-режиме (расширяемо: |C64|...)
    .open = tzx_open,
};

const tape_source_t* tzx_get_source(void) {
    return &s_tzx_source;
}
