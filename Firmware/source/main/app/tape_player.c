#include "tape_encoder.h"
#include "esp_heap_caps.h" // Для PSRAM
#include "tape_player.h"
#include "hal_tape.h"
#include "hal_piezo.h"
#include "tape_source.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#include <string.h>
#include <stdlib.h>
#include <stdio.h>

static const char *TAG = "tape_player";

#define TASK_STACK_SIZE 4096
#define TASK_PRIORITY   5
#define QUEUE_LENGTH    10

// Тактовая частота RMT в МГц (для пересчёта тиков в микросекунды: ticks / 20 =
// мкс). ВАЖНО: 20 (см. rc42 — RMT переведён 40→20 МГц). НЕ 40!
#define TAPE_RMT_TICK_HZ_MHZ 20

static QueueHandle_t s_cmd_queue = NULL;
static tape_status_t s_status = {0};

static uint32_t *s_block_durations_us = NULL;   // PSRAM (alloc в tape_player_init)
static uint64_t s_total_duration_us = 0;

// Внутренние переменные задачи
static tape_info_t *s_tape_info_p = NULL;   // выделяется в PSRAM (tape_player_init)
#define s_tape_info (*s_tape_info_p)        // прозрачный доступ (код без изменений)
static char s_current_path[512];
static uint32_t s_pause_ms = 1000;
static uint8_t s_volume = 25;      // Текущая громкость
static bool s_ui_sound_enabled = true;
static uint8_t s_prev_volume = 50; // Запоминаем громкость до mute
static bool s_zx_border = true;
static uint8_t s_watermark_opa = 40;   // прозрачность watermark, % (0 = выкл.)

// Переменные для отслеживания времени и прогресса
static int64_t s_block_start_time_us = 0;
static int64_t s_pause_start_time_us = 0;
static int64_t s_wait_start_time_us = 0;
// UI-курсор: блок, который сейчас РЕАЛЬНО звучит (для окна/бара). В бесшовном
// конвейере расходится с current_block (энкодерный) на глубину RMT-очереди.
// ui_block вычисляется из «идеального» времени от начала воспроизведения.
static int64_t s_play_start_time_us = 0; // старт воспроизведения (для UI-таймлайна)
// === детектор under-run (RMT замолчал, а данные ещё есть; LOGD) ===
static int64_t s_underrun_start_us = 0;
static uint32_t s_underrun_count = 0;

// Буфер под сырые данные блока (flag + payload + checksum).
// Невладеющий указатель на предзагруженный блок — памятью не владеет.
static uint8_t *s_block_data = NULL;

// Предзагруженные данные всех блоков в PSRAM (см. preload_all_blocks)
static uint8_t **s_preloaded_data = NULL;   // PSRAM (массив указателей, alloc в init)
static size_t  *s_preloaded_len  = NULL;    // PSRAM

// ===== Навигация: стек циклов (TZX Loop 0x24/0x25) =====
// Гибридная модель: связи в блоках (loop_count) + стек выполнения в плеере.
// Поддерживает вложенные циклы. Пока (без Loop-блоков) стек пуст.
#define MAX_LOOP_DEPTH 8
typedef struct {
    int      start_block;   // индекс блока ПЕРВОГО после LOOP_START
    uint16_t count;         // сколько раз осталось повторить
} loop_frame_t;
static loop_frame_t s_loop_stack[MAX_LOOP_DEPTH];
static int          s_loop_depth = 0;

// ===== Навигация: стек вызовов (TZX Call/Return 0x26/0x27) =====
// CALL: push кадр (return_block = след. блок, offsets = массив, cur = текущий,
// count = N) → прыжок на from + offsets[0].
// RETURN: peek кадр → если cur < count-1: cur++, прыжок на from + offsets[cur];
//         иначе pop → return_block.
#define MAX_CALL_DEPTH 8
typedef struct {
    int       return_block;   // куда вернуться (блок после CALL)
    int16_t  *offsets;        // массив смещений (в блоках, relative к CALL-блоку)
    uint16_t  count;          // всего вызовов (N)
    uint16_t  cur;            // индекс текущего вызова
    int       call_block;     // индекс блока CALL (база для offsets)
} call_frame_t;
static call_frame_t s_call_stack[MAX_CALL_DEPTH];
static int          s_call_depth = 0;

// N буферов импульсов (выделяются во внутренней RAM).
// Больше буферов -> глубже конвейер -> следующий блок заливается в очередь
// RMT задолго до опустошения -> нет разрыва на бесшовных стыках (Speedlock).
// ВАЖНО: должно быть <= trans_queue_depth (очередь RMT).
#define TAPE_NUM_BUFS 6
static rmt_symbol_word_t *s_buf[TAPE_NUM_BUFS] = { NULL };
static int  s_next_buf = 0;         // индекс следующего буфера для заливки
static bool s_chunk_ready = false;  // Есть ли готовый чанк, ожидающий отправки

// ------------------------------------------------------------
// Вспомогательные функции
// ------------------------------------------------------------
void tape_player_set_pause_ms(uint32_t pause_ms) {
    s_pause_ms = pause_ms;
}

uint32_t tape_player_get_pause_ms(void) {
    return s_pause_ms;
}

void tape_player_set_volume(uint8_t vol) {
    if (vol > 100) vol = 100;
    if (vol > 0) s_prev_volume = vol; // Запоминаем последнее нормальное значение
    s_volume = vol;
    hal_piezo_set_volume(s_volume);
}

uint8_t tape_player_get_volume(void) {
    return hal_piezo_get_volume();
}

void tape_player_toggle_mute(void) {
    uint8_t current_vol = tape_player_get_volume();
    
    if (current_vol > 0) {
        s_prev_volume = current_vol;  // Запоминаем
        tape_player_set_volume(0);    // Выключаем
    } else {
        // Включаем обратно (если 0, ставим дефолт 25)
        tape_player_set_volume(s_prev_volume > 0 ? s_prev_volume : 25);
    }
}

void tape_player_play_click(void) {
    if (s_ui_sound_enabled) { // <--- Проверяем флаг
        hal_tape_play_click();
    }
}

void tape_player_get_info(tape_info_t *out_info) {
    if (!out_info) return;
    memcpy(out_info, &s_tape_info, sizeof(tape_info_t));
}

void tape_player_get_status(tape_status_t *out_status) {
    if (!out_status) return;
    // Копируем volatile данные побайтово
    memcpy(out_status, &s_status, sizeof(tape_status_t));
}

esp_err_t tape_player_send_cmd(tape_cmd_t cmd, const char *path, int block_index) {
    if (!s_cmd_queue) return ESP_ERR_INVALID_STATE;

    // НЕ трогаем RMT из UI-потока: каналом управляет ТОЛЬКО задача плеера
    // (иначе гонка при пересоздании каналов в hal_tape_stop_all).
    // Мгновенность обеспечивает задача при обработке команды (очередь, ~мс).

    tape_cmd_msg_t msg = {0};
    msg.cmd = cmd;
    if (path) {
        snprintf(msg.arg.path, sizeof(msg.arg.path), "%s", path);
    } else {
        msg.arg.block_index = block_index;
    }

    if (xQueueSend(s_cmd_queue, &msg, pdMS_TO_TICKS(10)) != pdTRUE) {
        ESP_LOGW(TAG, "Cmd queue full!");
        return ESP_FAIL;
    }
    return ESP_OK;
}

static void update_status(tape_state_t state, int block_idx) {
    s_status.state = state;
    s_status.current_block = block_idx;
    s_status.total_blocks = s_tape_info.count;
}

// ===== rc6+: Пауза после блока (в мс) с учётом источника =====
// - TAP (use_ui_pause): пауза из UI (s_pause_ms), кроме бесшовного стыка HDR→DAT
// - TZX: pause_ms_after из файла
static uint32_t block_pause_after_ms(const tape_block_t *b) {
    if (b->use_ui_pause) {
        return s_pause_ms;
    }
    return b->pause_ms_after;
}

// ===== rc21: ТОЧНЫЙ расчёт длительности блока (по предзагруженным данным) =====
// idx — индекс блока (для доступа к s_preloaded_data / s_preloaded_len).
static uint32_t calculate_exact_duration_us(const tape_block_t *b, int idx) {
    // Пилот + синки
    uint64_t ticks = (uint64_t)b->timing.pilot_pulses * 2 * b->timing.pilot_len;
    ticks += (b->timing.sync1_len + b->timing.sync2_len);

    // Pulse Sequence (0x13): сумма полуволн массива
    if (b->pulse_seq && b->pulse_seq_len > 0) {
        for (uint32_t i = 0; i < b->pulse_seq_len; i++) ticks += b->pulse_seq[i];
        return (uint32_t)(ticks / TAPE_RMT_TICK_HZ_MHZ);
    }

    // Данные: точный проход по байтам предзагруженного блока
    const uint8_t *data = s_preloaded_data[idx];
    size_t data_len = s_preloaded_len[idx];
    if (data && data_len > 0) {
        // Direct Recording (0x15): каждый БИТ = ОДИН уровень длительностью
        // bit0_len (== bit1_len), а НЕ пара полуволн! (см. tape_encoder: direct).
        if (b->direct) {
            uint32_t total_bits = (uint32_t)data_len * 8;
            if (b->used_bits > 0 && b->used_bits < 8 && data_len > 0)
                total_bits = (uint32_t)(data_len - 1) * 8 + b->used_bits;
            ticks += (uint64_t)total_bits * b->timing.bit0_len;
            return (uint32_t)(ticks / TAPE_RMT_TICK_HZ_MHZ);
        }
        bool is_pure_data = (b->timing.sync1_len == 0);
        for (size_t byte_i = 0; byte_i < data_len; byte_i++) {
            int nbits = 8;
            // used_bits — только для Pure Data (0x14), последний байт
            if (is_pure_data && b->used_bits > 0 && b->used_bits < 8 && byte_i == data_len - 1)
                nbits = b->used_bits;
            for (int k = 0; k < nbits; k++) {
                uint16_t dur = ((data[byte_i] >> (7 - k)) & 1) ? b->timing.bit1_len : b->timing.bit0_len;
                ticks += 2 * dur;   // 1 бит = LOW+HIGH
            }
        }
    }

    return (uint32_t)(ticks / TAPE_RMT_TICK_HZ_MHZ);
}

static void free_pulse_buffers(void) {
    for (int i = 0; i < TAPE_NUM_BUFS; i++) {
        if (s_buf[i]) { heap_caps_free(s_buf[i]); s_buf[i] = NULL; }
    }
    s_chunk_ready = false;
}

// ===== rc6: Освобождение предзагруженных payload'ов (PSRAM) =====
static void free_preloaded_blocks(void) {
    for (int i = 0; i < TAPE_MAX_BLOCKS; i++) {
        if (s_preloaded_data[i]) {
            heap_caps_free(s_preloaded_data[i]);
            s_preloaded_data[i] = NULL;
        }
        s_preloaded_len[i] = 0;
    }
}

// ===== rc9: Освобождение pulse_seq (Pulse Sequence, TZX 0x13) =====
// ВАЖНО: вызывать ТОЛЬКО перед новым tape_open (который создаст новые pulse_seq).
// НЕ вызывать из preload_all_blocks — иначе освободим только что распарсенные данные!
static void free_pulse_seqs(void) {
    for (int i = 0; i < TAPE_MAX_BLOCKS; i++) {
        if (s_tape_info.blocks[i].pulse_seq) {
            heap_caps_free(s_tape_info.blocks[i].pulse_seq);
            s_tape_info.blocks[i].pulse_seq = NULL;
            s_tape_info.blocks[i].pulse_seq_len = 0;
        }
    }
}

// ===== rc6: Предзагрузка всех блоков файла в PSRAM =====
static int preload_all_blocks(const char *path, tape_info_t *info) {
    if (!path || !info || info->count == 0) return -1;

    free_preloaded_blocks();

    FILE *fp = fopen(path, "rb");
    if (!fp) {
        ESP_LOGE(TAG, "preload: fopen failed: %s", path);
        return -1;
    }

    int loaded = 0;
    for (int i = 0; i < info->count; i++) {
        tape_block_t *block = &info->blocks[i];

        if (block->payload_length == 0) {
            s_preloaded_data[i] = NULL;
            s_preloaded_len[i] = 0;
            loaded++;
            continue;
        }

        // ===== rc10: Pure Data (0x14) НЕ имеет flag-байта! =====
        // Формат данных блока (из парсера): has_flag, flag_byte, used_bits.
        // 0x10/0x11 — с flag + payload + checksum; 0x14 — без flag и без checksum.
        bool has_flag     = block->has_flag;
        bool has_checksum = has_flag;   // checksum только в блоках с flag

        size_t data_len = block->payload_length;
        if (has_flag)     data_len += 1;   // flag
        if (has_checksum) data_len += 1;   // checksum

        uint8_t *buf = heap_caps_malloc(data_len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!buf) {
            ESP_LOGE(TAG, "preload: OOM for block %d (%u bytes)", i, (unsigned)data_len);
            fclose(fp);
            free_preloaded_blocks();
            return -1;
        }

        size_t off = 0;
        if (has_flag) {
            buf[off++] = block->flag_byte;
        }
        fseek(fp, block->payload_offset, SEEK_SET);
        size_t read = fread(&buf[off], 1, block->payload_length, fp);
        if (read != block->payload_length) {
            ESP_LOGW(TAG, "preload: short read block %d", i);
            memset(&buf[off + read], 0, block->payload_length - read);
        }
        off += block->payload_length;

        if (has_checksum) {
            uint8_t cksum = 0;
            for (size_t j = 0; j < off; j++) cksum ^= buf[j];
            buf[off] = cksum;
        }

        s_preloaded_data[i] = buf;
        s_preloaded_len[i] = data_len;
        loaded++;
    }

    fclose(fp);
    ESP_LOGI(TAG, "preload: %d/%d blocks loaded into PSRAM", loaded, info->count);
    return 0;
}

// ===== Навигация: чистые функции переходов (задел под Loop/JUMP) =====

// Сбросить стек циклов и вызовов (при LOAD/STOP/SEEK — новый контекст).
static void player_reset_loops(void) {
    s_loop_depth = 0;
    s_call_depth = 0;
}

// Определить индекс СЛЕДУЮЩЕГО блока, начиная с `from`.
// Возвращает: индекс следующего блока, или -1 (дальше нет — конец).
//
// Обработка навигации:
//  - LOOP_START: push в стек (start = from+1, count = reps) → идём в тело цикла.
//  - LOOP_END:   peek стека → count>1: count--, прыжок на start (тело заново);
//                count==1: pop, идём дальше после цикла.
//  - JUMP:       прыжок на from + jump_offset.
// Прочие управляющие блоки (GROUP_*) не влияют на переход (просто идём дальше).
static int next_block_index(int from) {
    if (s_tape_info.count == 0) return -1;
    tape_block_t *cur = &s_tape_info.blocks[from];

    // --- Обработка текущего управляющего блока ---
    switch (cur->step) {
        case TAPE_STEP_LOOP_START:
            // Запоминаем: тело цикла начинается со следующего блока.
            if (s_loop_depth < MAX_LOOP_DEPTH) {
                s_loop_stack[s_loop_depth].start_block = from + 1;
                s_loop_stack[s_loop_depth].count = cur->loop_count;
                s_loop_depth++;
            }
            break;
        case TAPE_STEP_LOOP_END:
            if (s_loop_depth > 0) {
                int top = s_loop_depth - 1;
                if (s_loop_stack[top].count > 1) {
                    s_loop_stack[top].count--;
                    return s_loop_stack[top].start_block;   // тело заново
                } else {
                    s_loop_depth--;                          // цикл завершён
                }
            }
            break;
        case TAPE_STEP_JUMP:
            {
                int t = from + (int)cur->jump_offset;
                if (t >= 0 && t < s_tape_info.count) return t;
            }
            break;
        case TAPE_STEP_CALL:
            // Вызвать подпрограмму: push кадр → прыжок на первый offset.
            if (cur->call_count > 0 && cur->call_offsets &&
                s_call_depth < MAX_CALL_DEPTH) {
                int t = from + (int)cur->call_offsets[0];
                if (t >= 0 && t < s_tape_info.count) {
                    call_frame_t *f = &s_call_stack[s_call_depth++];
                    f->return_block = from + 1;      // сюда вернёмся после подпрограммы
                    f->offsets      = cur->call_offsets;
                    f->count        = cur->call_count;
                    f->cur          = 0;
                    f->call_block   = from;
                    return t;
                }
            }
            break;
        case TAPE_STEP_RETURN:
            // Конец подпрограммы: следующий необработанный offset или возврат.
            if (s_call_depth > 0) {
                call_frame_t *f = &s_call_stack[s_call_depth - 1];
                if (f->cur + 1 < f->count) {
                    f->cur++;
                    int t = f->call_block + (int)f->offsets[f->cur];
                    if (t >= 0 && t < s_tape_info.count) return t;
                }
                int back = f->return_block;
                s_call_depth--;
                if (back >= 0 && back < s_tape_info.count) return back;
            }
            break;
        default:
            break;
    }

    int n = from + 1;
    if (n >= s_tape_info.count) return -1;   // конец файла
    return n;
}

// Продвинуть навигацию, пока не найдём «играбельный» блок (PLAY) или
// управляющий терминальный (PAUSE). Используется при СТАРТЕ/возобновлении:
// если текущий блок — управляющий (Jump/Group/Loop/Call/Return), звука нет,
// и бесшовный цикл не войдёт в PLAYING — поэтому «докручиваем» здесь.
// Возвращает индекс играбельного блока, или -1 (дальше нет).
static int player_advance_to_playable(int from) {
    int idx = from;
    int guard = 0;
    while (idx >= 0 && idx < s_tape_info.count && guard++ < 100000) {
        tape_step_t st = s_tape_info.blocks[idx].step;
        if (st == TAPE_STEP_PLAY || st == TAPE_STEP_PAUSE || st == TAPE_STEP_SELECT) return idx;
        int nxt = next_block_index(idx);
        if (nxt < 0) return -1;
        idx = nxt;
    }
    return -1;
}

// ===== rc6: Играть текущий блок (без файловых операций) =====
// rc10: безопасный пинг-понг — буферы перезаписываются только когда свободны.
// Возвращает: сколько символов уже отправлено в RMT (0 = только инициализация).
static int play_current_block(void) {
    if (s_tape_info.count == 0) return 0;

    tape_block_t *block = &s_tape_info.blocks[s_status.current_block];

    // Управляющие блоки (Loop/Jump/Group) НЕ издают звук — не инициализируем
    // энкодер. Возврат 0 заставит бесшовный цикл сразу перейти к следующему
    // блоку (см. обработку encoder_empty в tape_player_task).
    // PAUSE(0x20)/SELECT(0x28): «стоп-мотор» — сразу уходим в PAUSED (важно при
    // старте: цикл PLAYING не будет выполняться, а UI должен увидеть паузу и для
    // SELECT — показать модалку выбора).
    if (block->step == TAPE_STEP_PAUSE || block->step == TAPE_STEP_SELECT) {
        update_status(TAPE_STATE_PAUSED, s_status.current_block);
        return 0;
    }
    if (block->step != TAPE_STEP_PLAY) {
        return 0;
    }

    ESP_LOGI(TAG, "Playing block %d/%d", s_status.current_block + 1, s_tape_info.count);

    // s_block_data — невладеющий указатель, не освобождаем
    s_block_data = NULL;

    // Буферы: выделяем один раз, переиспользуем (глубокий конвейер)
    if (!s_buf[0]) {
        for (int i = 0; i < TAPE_NUM_BUFS; i++) {
            if (s_buf[i]) { heap_caps_free(s_buf[i]); s_buf[i] = NULL; }
        }

        size_t buf_size = TAPE_ENCODER_CHUNK_SIZE * sizeof(rmt_symbol_word_t);
        // Буферы RMT — во ВНУТРЕННЕЙ RAM (не PSRAM): PSRAM через кэш может
        // давать сбои/задержки для RMT -> искажение сигнала.
        for (int i = 0; i < TAPE_NUM_BUFS; i++) {
            s_buf[i] = heap_caps_malloc(buf_size, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        }

        for (int i = 0; i < TAPE_NUM_BUFS; i++) {
            if (!s_buf[i]) {
                ESP_LOGE(TAG, "OOM for pulse buffers!");
                free_pulse_buffers();
                return 0;
            }
        }
    }

    // Берём предзагруженные данные
    s_block_data = s_preloaded_data[s_status.current_block];
    if (!s_block_data && block->payload_length > 0) {
        ESP_LOGE(TAG, "No preloaded data for block %d!", s_status.current_block);
        return 0;
    }

    // Инициализируем энкодер нового блока
    tape_encoder_init(block, s_block_data, s_preloaded_len[s_status.current_block]);
    s_chunk_ready = false;

    s_block_start_time_us = esp_timer_get_time();
    s_underrun_start_us = 0;
    update_status(TAPE_STATE_PLAYING, s_status.current_block);

    // === ЗАЛИВКА БЛОКА В ОЧЕРЕДЬ RMT ===
    // Благодаря 3 буферам заливаем даже когда RMT ещё играет предыдущий блок
    // -> на бесшовных стыках (pause=0) НЕТ разрыва сигнала (критично для Speedlock).
    int sent = 0;
    while (hal_tape_get_in_flight() < TAPE_NUM_BUFS) {
        size_t gen = tape_encoder_get_next_chunk(s_buf[s_next_buf], TAPE_ENCODER_CHUNK_SIZE);
        if (gen == 0) break;
        if (hal_tape_send_pulses(s_buf[s_next_buf], gen) != ESP_OK) break;
        s_next_buf = (s_next_buf + 1) % TAPE_NUM_BUFS;
        sent++;
    }
    (void)sent;
    return sent;
}

// ===== UI-таймлайн: какой блок РЕАЛЬНО звучит по прошедшему времени =====
// Идём по блокам, накапливая их длительности (+ паузы после). Как только
// накопленное время превышает реально прошедшее (now - s_play_start_time_us) —
// это и есть звучащий блок. Так UI не «убегает» вперёд при глубоком конвейере.
// Возвращает 0, если таймлайн валиден; ui_block / прогресс записываются в s_status.
static void update_ui_from_timeline(int64_t now) {
    if (s_total_duration_us == 0 || s_play_start_time_us == 0) return;

    uint64_t wall_us = (uint64_t)(now - s_play_start_time_us);
    if (now < s_play_start_time_us) wall_us = 0;

    uint64_t acc = 0;
    for (int i = 0; i < s_tape_info.count; i++) {
        uint64_t db = s_block_durations_us[i];
        uint64_t dp = (i < s_tape_info.count - 1) ? (block_pause_after_ms(&s_tape_info.blocks[i]) * 1000ULL) : 0;
        if (wall_us < acc + db) {
            // Звучит блок i.
            uint32_t bpct = (db > 0) ? (uint32_t)(((wall_us - acc) * 100) / db) : 0;
            s_status.ui_block = i;
            s_status.block_progress_pct = (bpct > 100) ? 100 : bpct;
            uint32_t tpct = (uint32_t)((wall_us * 100) / s_total_duration_us);
            s_status.total_progress_pct = (tpct > 100) ? 100 : tpct;
            return;
        }
        acc += db;
        if (wall_us < acc + dp) {
            // Идёт пауза после блока i — показываем блок i на 100%.
            s_status.ui_block = i;
            s_status.block_progress_pct = 100;
            uint32_t tpct = (uint32_t)((wall_us * 100) / s_total_duration_us);
            s_status.total_progress_pct = (tpct > 100) ? 100 : tpct;
            return;
        }
        acc += dp;
    }
    // Всё проиграно.
    s_status.ui_block = s_tape_info.count - 1;
    s_status.block_progress_pct = 100;
    s_status.total_progress_pct = 100;
}

// «Идеальное» время (µs) от начала до старта блока idx (сумма длительностей+пауз).
static uint64_t ideal_time_of(int idx) {
    uint64_t acc = 0;
    for (int i = 0; i < idx && i < s_tape_info.count; i++) {
        acc += s_block_durations_us[i];
        if (i < s_tape_info.count - 1) acc += (block_pause_after_ms(&s_tape_info.blocks[i]) * 1000ULL);
    }
    return acc;
}

// Привязать UI-таймлайн к старту блока idx «сейчас» (при PLAY/SEEK/STOP/LOAD).
// Так ui_block и прогресс верны с любой точки старта.
static void ui_timeline_anchor(int64_t now, int idx) {
    s_play_start_time_us = now - (int64_t)ideal_time_of(idx);
    s_status.ui_block = idx;
    if (s_total_duration_us > 0) {
        uint64_t t = ideal_time_of(idx);
        uint32_t tpct = (uint32_t)((t * 100) / s_total_duration_us);
        s_status.total_progress_pct = (tpct > 100) ? 100 : tpct;
    }
    s_status.block_progress_pct = 0;
}

// Пересчитывает общий прогресс, когда мы просто стоим на блоке (STOPPED/PAUSED)
static void update_total_progress_for_current_block(void) {
    if (s_total_duration_us == 0) return;
    
    uint64_t base_time_us = 0;
    for (int i = 0; i < s_status.current_block; i++) {
        base_time_us += s_block_durations_us[i];
        // Пауза после блока — ТА ЖE логика, что в s_total_duration_us (иначе
        // общий прогресс может «уменьшаться» при переходе между блоками).
        base_time_us += (block_pause_after_ms(&s_tape_info.blocks[i]) * 1000ULL);
    }
    
    s_status.block_progress_pct = 0;
    s_status.total_progress_pct = (uint32_t)((base_time_us * 100) / s_total_duration_us);
}
// ------------------------------------------------------------
// Основная задача плеера
// ------------------------------------------------------------
static void tape_player_task(void *arg) {
    tape_cmd_msg_t msg;
    int64_t now;

    // Зарегистрировать себя для нотификации из RMT-колбэка
    hal_tape_set_player_task(xTaskGetCurrentTaskHandle());

    while (1) {
        // Во время воспроизведения ждём нотификацию от RMT (мгновенно при
        // освобождении места) ИЛИ короткий таймаут (для команд/прогресса).
        // В остальных состояниях — обычное ожидание команды.
        TickType_t wait = 0;
        if (s_status.state == TAPE_STATE_PLAYING) {
            wait = 0;   // не блокируемся: сначала обработаем буферы/нотификацию ниже
        } else {
            wait = pdMS_TO_TICKS(10);   // STOPPED/PAUSED/WAITING — обычное ожидание
        }

        if (xQueueReceive(s_cmd_queue, &msg, wait) == pdTRUE) {
            // --- ОБРАБОТКА КОМАНД ---
            switch (msg.cmd) {
                case TAPE_CMD_LOAD_FILE:
                    hal_tape_abort();
                    free_pulse_buffers();
                    free_preloaded_blocks();
                    free_pulse_seqs();   // rc9: освободить старые Pulse Sequence ПЕРЕД tape_open
                    s_block_data = NULL;
                    tape_encoder_reset_level(); // rc10: сброс сквозного уровня сигнала

                    if (tape_open(msg.arg.path, &s_tape_info, TAPE_SYS_DEFAULT) == 0) {
                        snprintf(s_current_path, sizeof(s_current_path), "%s", msg.arg.path);
                        player_reset_loops();
                        update_status(TAPE_STATE_STOPPED, 0);
                        s_status.block_progress_pct = 0;
                        s_status.total_progress_pct = 0;

                        ESP_LOGI(TAG, "Loaded: %s (%d blocks)", msg.arg.path, s_tape_info.count);

                        // rc6: Предзагружаем все блоки в PSRAM
                        if (preload_all_blocks(msg.arg.path, &s_tape_info) != 0) {
                            ESP_LOGE(TAG, "Preload failed for %s", msg.arg.path);
                        }

                        s_total_duration_us = 0;
                        for (int i = 0; i < s_tape_info.count; i++) {
                            s_block_durations_us[i] = calculate_exact_duration_us(&s_tape_info.blocks[i], i);
                            s_total_duration_us += s_block_durations_us[i];

                            if (i < s_tape_info.count - 1) {
                                s_total_duration_us += (block_pause_after_ms(&s_tape_info.blocks[i]) * 1000ULL);
                            }
                        }
                        ESP_LOGI(TAG, "Total estimated duration: %llu ms", s_total_duration_us / 1000);
                        ui_timeline_anchor(esp_timer_get_time(), s_status.current_block);
                    } else {
                        ESP_LOGE(TAG, "Failed to load %s", msg.arg.path);
                    }
                    break;

                case TAPE_CMD_SEEK_BLOCK:
                    if (msg.arg.block_index >= 0 && msg.arg.block_index < s_tape_info.count) {
                        bool was_playing = (s_status.state == TAPE_STATE_PLAYING || s_status.state == TAPE_STATE_WAITING);
                        hal_tape_abort();
                        player_reset_loops();   // SEEK — новый контекст, стек очищен
                        s_status.current_block = msg.arg.block_index;
                        ui_timeline_anchor(esp_timer_get_time(), s_status.current_block);
                        
                        if (was_playing) {
                            play_current_block(); // Автозапуск при перемотке во время игры
                        } else {
                            update_total_progress_for_current_block();
                            update_status(s_status.state, s_status.current_block); // Остаемся на паузе/стопе
                        }
                    }
                    break;

                case TAPE_CMD_SELECT:
                    // 0x28: пользователь выбрал селект с индексом block_index.
                    // Переход на (текущий SELECT-блок + select_offsets[choice]).
                    {
                        int sb = s_status.current_block;
                        if (sb >= 0 && sb < s_tape_info.count &&
                            s_tape_info.blocks[sb].step == TAPE_STEP_SELECT &&
                            s_tape_info.blocks[sb].select_offsets &&
                            msg.arg.block_index >= 0 &&
                            msg.arg.block_index < s_tape_info.blocks[sb].select_count) {
                            int tgt = sb + (int)s_tape_info.blocks[sb].select_offsets[msg.arg.block_index];
                            if (tgt >= 0 && tgt < s_tape_info.count) {
                                hal_tape_abort();
                                player_reset_loops();
                                // Цель может быть служебной (IGNORE) — докручиваем
                                // до первого PLAY/PAUSE/SELECT.
                                int adv = player_advance_to_playable(tgt);
                                // 🔴 Если после докрутки пришли в ТОТ ЖЕ SELECT-блок
                                // («возврат в меню» — напр. Inicio: offset -1 → начало
                                // файла → снова то же меню) — это НЕ переход, а выход.
                                // Смысла нет (мы уже в меню) → STOP (полная остановка).
                                if (adv == sb) {
                                    ESP_LOGI(TAG, "SELECT choice %d -> same menu => STOP",
                                             msg.arg.block_index);
                                    s_status.current_block = 0;
                                    update_status(TAPE_STATE_STOPPED, 0);
                                    update_total_progress_for_current_block();
                                } else {
                                    s_status.current_block = (adv >= 0) ? adv : tgt;
                                    ui_timeline_anchor(esp_timer_get_time(), s_status.current_block);
                                    play_current_block();      // запуск/пауза выбранного
                                    ESP_LOGI(TAG, "SELECT choice %d -> block %d (adv %d)",
                                             msg.arg.block_index, tgt, adv);
                                }
                            } else {
                                ESP_LOGW(TAG, "SELECT choice %d -> target %d out of range",
                                         msg.arg.block_index, tgt);
                            }
                        }
                    }
                    break;

                case TAPE_CMD_PLAY:
                    if (s_status.state == TAPE_STATE_STOPPED || s_status.state == TAPE_STATE_PAUSED) {
                        hal_tape_abort();   // очистить возможный idle-LOW из паузы
                        // Если стоим на блоке-шаге PAUSE (0x20 pause=0) — при
                        // возобновлении переходим к следующему блоку.
                        if (s_tape_info.blocks[s_status.current_block].step == TAPE_STEP_PAUSE) {
                            int nxt = next_block_index(s_status.current_block);
                            if (nxt >= 0) s_status.current_block = nxt;
                        }
                        // Управляющие блоки (Jump/Group/Loop/Call/Return) не звучат —
                        // докручиваем навигацию до первого PLAY/PAUSE (иначе цикл
                        // не войдёт в PLAYING и воспроизведение не начнётся).
                        int adv = player_advance_to_playable(s_status.current_block);
                        if (adv >= 0) s_status.current_block = adv;
                        ui_timeline_anchor(esp_timer_get_time(), s_status.current_block);
                        play_current_block();
                    }
                    break;

                case TAPE_CMD_PAUSE:
                    if (s_status.state == TAPE_STATE_PLAYING) {
                        // 1. Останавливаем и чистим; линию — в LOW (Spectrum не должен
                        //    «слышать» фон в паузе — иначе ложные полосы и срыв Speedlock)
                        hal_tape_idle_low_now();
                        free_pulse_buffers();
                        s_block_data = NULL;

                        // 2. Сбрасываем прогресс текущего блока
                        s_pause_start_time_us = esp_timer_get_time();
                        s_status.block_progress_pct = 0;

                        // 3. Пересчитываем общий прогресс на начало текущего блока
                        if (s_total_duration_us > 0) {
                            uint64_t base = 0;
                            for (int i = 0; i < s_status.current_block; i++) {
                                base += s_block_durations_us[i];
                                base += (s_pause_ms * 1000ULL);
                            }
                            s_status.total_progress_pct = (uint32_t)((base * 100) / s_total_duration_us);
                        }

                        update_status(TAPE_STATE_PAUSED, s_status.current_block);
                    } else if (s_status.state == TAPE_STATE_WAITING) {
                        hal_tape_abort();
                        update_status(TAPE_STATE_STOPPED, s_status.current_block);
                    }
                    break;

                case TAPE_CMD_STOP:
                    hal_tape_idle_low_now();   // линию — в LOW (тишина в стопе)
                    free_pulse_buffers();
                    s_block_data = NULL;
                    
                    // Сбрасываем прогресс и переходим на нулевой блок
                    s_status.block_progress_pct = 0;
                    s_status.total_progress_pct = 0;
                    
                    // ВАЖНО: принудительно переходим на первый блок!
                    player_reset_loops();   // STOP — полный сброс, стек циклов очищен
                    update_status(TAPE_STATE_STOPPED, 0);
                    ui_timeline_anchor(esp_timer_get_time(), 0);
                    break;

                case TAPE_CMD_NEXT:
                    if (s_status.current_block < s_tape_info.count - 1) {
                        bool was_playing = (s_status.state == TAPE_STATE_PLAYING || s_status.state == TAPE_STATE_WAITING);
                        hal_tape_abort();
                        s_status.current_block++;
                        ui_timeline_anchor(esp_timer_get_time(), s_status.current_block);
                        
                        if (was_playing) {
                            if (s_status.state == TAPE_STATE_WAITING) {
                                // Перезапускаем таймер ожидания
                                s_wait_start_time_us = esp_timer_get_time();
                                update_total_progress_for_current_block(); // Обновляем бар при перескоке в паузе
                            } else {
                                play_current_block();
                            }
                        } else {
                            update_total_progress_for_current_block();
                            update_status(s_status.state, s_status.current_block);
                        }
                    }
                    break;

                case TAPE_CMD_PREV:
                    if (s_status.current_block > 0) {
                        bool was_playing = (s_status.state == TAPE_STATE_PLAYING || s_status.state == TAPE_STATE_WAITING);
                        hal_tape_abort();
                        s_status.current_block--;
                        ui_timeline_anchor(esp_timer_get_time(), s_status.current_block);
                        
                        if (was_playing) {
                            if (s_status.state == TAPE_STATE_WAITING) {
                                s_wait_start_time_us = esp_timer_get_time();
                                update_total_progress_for_current_block(); // Обновляем бар при перескоке в паузе
                            } else {
                                play_current_block();
                            }
                        } else {
                            update_total_progress_for_current_block();
                            update_status(s_status.state, s_status.current_block);
                        }
                    }
                    break;
            }
        }

        // --- ОБНОВЛЕНИЕ СОСТОЯНИЙ И ПРОГРЕССА ---
        now = esp_timer_get_time();

        switch (s_status.state) {
            case TAPE_STATE_PLAYING: {
                bool encoder_empty = false;

                // Внешний цикл: повторяем набивку после бесшовного перехода между блоками
                for (;;) {
                    encoder_empty = false;

                    // 1. Набиваем буферы RMT, пока есть место в очереди
                    while (hal_tape_get_in_flight() < TAPE_NUM_BUFS) {
                        rmt_symbol_word_t *buf = s_buf[s_next_buf];
                        size_t gen = tape_encoder_get_next_chunk(buf, TAPE_ENCODER_CHUNK_SIZE);

                        if (gen == 0) {
                            encoder_empty = true; // Текущий блок программно полностью отдан
                            break;
                        }

                        esp_err_t err = hal_tape_send_pulses(buf, gen);
                        if (err != ESP_OK) {
                            ESP_LOGE(TAG, "Failed to send chunk!");
                            break;
                        }
                        s_next_buf = (s_next_buf + 1) % TAPE_NUM_BUFS;
                    }

                    // Детектор under-run: RMT замолчал, а данные ещё есть.
                    if (!encoder_empty && hal_tape_get_in_flight() == 0) {
                        if (s_underrun_start_us == 0) {
                            s_underrun_start_us = now;
                        } else if ((now - s_underrun_start_us) > 200) { // > 200 мкс тишины
                            s_underrun_count++;
                            ESP_LOGD(TAG, "UNDERRUN #%u on block %d: RMT idle %lld us, enc not empty",
                                     (unsigned)s_underrun_count, s_status.current_block + 1,
                                     (long long)(now - s_underrun_start_us));
                            s_underrun_start_us = 0;
                        }
                    } else {
                        s_underrun_start_us = 0;
                    }

                    // 2. БЕСШОВНЫЙ СТЫК БЛОКОВ
                    if (!encoder_empty) {
                        break; // текущий блок ещё отдаёт данные — выходим, продолжим позже
                    }

                    tape_block_t *cur = &s_tape_info.blocks[s_status.current_block];

                    // TAPE_STEP_PAUSE (0x20 pause=0) — «стоп-мотор»: дождаться
                    // окончания звука и уйти в PAUSED (как нажатие кнопки PAUSE).
                    // TAPE_STEP_SELECT (0x28) — то же (пауза), но UI покажет модалку
                    // выбора селектов (по step == TAPE_STEP_SELECT).
                    if (cur->step == TAPE_STEP_PAUSE || cur->step == TAPE_STEP_SELECT) {
                        if (hal_tape_is_busy() == false) {
                            free_pulse_buffers();
                            s_block_data = NULL;
                            hal_tape_idle_low_now();          // линия в LOW (тишина)
                            s_pause_start_time_us = now;
                            update_status(TAPE_STATE_PAUSED, s_status.current_block);
                        }
                        break; // выходим из for(;;)
                    }

                    // Определяем, есть ли пауза после текущего блока:
                    // - TAP: use_ui_pause → пауза из UI (s_pause_ms)
                    // - TZX: pause_ms_after из файла (0 = бесшовный стык Turbo-цепочек)
                    bool has_pause = false;
                    if (cur->use_ui_pause) {
                        has_pause = (s_pause_ms > 0);
                    } else {
                        has_pause = (cur->pause_ms_after > 0);
                    }

                    // Навигация: куда идти дальше (-1 = конец файла)
                    int next_idx = next_block_index(s_status.current_block);

                    // Если паузы нет и есть следующий блок — мгновенный бесшовный переход
                    if (!has_pause && next_idx >= 0) {
                        s_status.current_block = next_idx;
                        play_current_block(); // инициализация нового блока
                        continue;             // → снова наполнить буферы (for(;;))
                    }
                    else {
                        // Если пауза реально нужна — ждём физического окончания звука RMT
                        if (hal_tape_is_busy() == false) {
                            free_pulse_buffers();
                            s_block_data = NULL;

                            // Пауза на уровне LOW (линия «в ноль») — как в эталоне
                            // (Spectrum ждёт тишину; критично для Speedlock).
                            uint32_t pause_ms = cur->use_ui_pause ? s_pause_ms : cur->pause_ms_after;
                            hal_tape_send_idle_low(pause_ms);

                            s_wait_start_time_us = now;
                            update_status(TAPE_STATE_WAITING, s_status.current_block);

                            if (s_status.current_block == s_tape_info.count - 1) {
                                s_status.block_progress_pct = 100;
                                s_status.total_progress_pct = 100;
                            }
                        }
                        break; // выходим из for(;;)
                    }
                }

                // 3. Обновление прогресса: по UI-таймлайну (UI-курсор отстаёт от
                // «энкодерного» current_block на глубину RMT-очереди — иначе окно
                // и бар «убегают» вперёд, особенно на длинных блоках 0x15).
                if (s_status.state != TAPE_STATE_PLAYING) {
                    break; // перешли в WAITING внутри цикла — прогресс не трогаем
                }
                update_ui_from_timeline(now);
                break;
            }

            case TAPE_STATE_WAITING: {
                uint32_t wait_ms = s_pause_ms;
                if (s_status.current_block < s_tape_info.count) {
                    tape_block_t *cur = &s_tape_info.blocks[s_status.current_block];
                    if (cur->use_ui_pause) {
                        wait_ms = s_pause_ms;      // TAP: пауза из UI
                    } else if (cur->pause_ms_after > 0) {
                        wait_ms = cur->pause_ms_after; // TZX: пауза из файла
                    } else if (cur->timing.sync1_len == 0) {
                        wait_ms = 5;               // TZX Pure Data: минимальная склейка
                    }
                }
                
                if ((now - s_wait_start_time_us) >= (wait_ms * 1000ULL)) {
                    int next_idx = next_block_index(s_status.current_block);
                    if (next_idx >= 0) {
                        s_status.current_block = next_idx;
                        // If the next step is an explicit PAUSE ("stop motor", 0x20
                        // with pause=0) go to PAUSED instead of playing.
                        if (s_tape_info.blocks[next_idx].step == TAPE_STEP_PAUSE) {
                            hal_tape_idle_low_now();
                            s_pause_start_time_us = now;
                            update_status(TAPE_STATE_PAUSED, next_idx);
                        } else {
                            play_current_block();
                        }
                    } else {
                        // Конец файла: дождаться, пока RMT физически отыграет
                        // залитые чанки (иначе обрыв теряет хвост блока).
                        if (hal_tape_is_busy() == false) {
                            ESP_LOGI(TAG, "End of file");
                            hal_tape_idle_low_now();   // конец файла — линию в LOW
                            update_status(TAPE_STATE_STOPPED, 0);
                            s_status.block_progress_pct = 0;
                            s_status.total_progress_pct = 0;
                        }
                    }
                } else {
                    uint64_t base_time_us = 0;
                    for (int i = 0; i <= s_status.current_block; i++) {
                        base_time_us += s_block_durations_us[i];
                        if (i < s_tape_info.count - 1) {
                            base_time_us += (block_pause_after_ms(&s_tape_info.blocks[i]) * 1000ULL);
                        }
                    }
                    base_time_us -= (wait_ms * 1000ULL); 
                    
                    uint64_t current_elapsed_us = base_time_us + (now - s_wait_start_time_us);
                    
                    if (s_total_duration_us > 0) {
                        uint32_t total_pct = (current_elapsed_us * 100) / s_total_duration_us;
                        s_status.total_progress_pct = (total_pct > 100) ? 100 : total_pct;
                    }
                }
                break;
            }

            default:
                break;
        }

        // Если играем и очередь RMT заполнена — ждём нотификацию от колбэка
        // (мгновенный выход при освобождении) с таймаутом-страховкой.
        if (s_status.state == TAPE_STATE_PLAYING && hal_tape_get_in_flight() >= TAPE_NUM_BUFS) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5));
        } else {
            // Свободный слот в очереди (или не играем) — отдаём CPU другим
            // задачам (IDLE/Watchdog/LVGL), НЕ рвя конвейер: 6 буферов = ~2 сек запаса.
            vTaskDelay(pdMS_TO_TICKS(1));
        }

    }
}

// ------------------------------------------------------------
// Инициализация
// ------------------------------------------------------------
esp_err_t tape_player_init(void) {
    // tape_info_t (128..2048 блоков) — во внешней PSRAM (освобождает внутр. RAM).
    if (!s_tape_info_p) {
        s_tape_info_p = heap_caps_calloc(1, sizeof(tape_info_t), MALLOC_CAP_SPIRAM);
        if (!s_tape_info_p) {
            ESP_LOGE(TAG, "PSRAM alloc for tape_info failed");
            return ESP_ERR_NO_MEM;
        }
    }
    // Вспомогательные массивы (по TAPE_MAX_BLOCKS) — в PSRAM (внутр. RAM дефицитна).
    if (!s_block_durations_us) {
        s_block_durations_us = heap_caps_calloc(TAPE_MAX_BLOCKS, sizeof(uint32_t), MALLOC_CAP_SPIRAM);
        s_preloaded_data     = heap_caps_calloc(TAPE_MAX_BLOCKS, sizeof(uint8_t *), MALLOC_CAP_SPIRAM);
        s_preloaded_len      = heap_caps_calloc(TAPE_MAX_BLOCKS, sizeof(size_t), MALLOC_CAP_SPIRAM);
        if (!s_block_durations_us || !s_preloaded_data || !s_preloaded_len) {
            ESP_LOGE(TAG, "PSRAM alloc for block arrays failed");
            return ESP_ERR_NO_MEM;
        }
    }
    s_cmd_queue = xQueueCreate(QUEUE_LENGTH, sizeof(tape_cmd_msg_t));
    if (!s_cmd_queue) return ESP_ERR_NO_MEM;

    BaseType_t res = xTaskCreate(tape_player_task, "tape_player", 
                                 TASK_STACK_SIZE, NULL, 
                                 TASK_PRIORITY, NULL);
    if (res != pdPASS) return ESP_FAIL;

    ESP_LOGI(TAG, "Player task started");
    return ESP_OK;
}

void tape_player_set_ui_sound(bool enabled) {
    s_ui_sound_enabled = enabled;
}

bool tape_player_get_ui_sound(void) {
    return s_ui_sound_enabled;
}

void tape_player_set_tape_sound(bool enabled) {
    hal_tape_set_tape_sound(enabled);
}

bool tape_player_get_tape_sound(void) {
    return hal_tape_get_tape_sound();
}

void tape_player_set_zx_border(bool enabled) {
    s_zx_border = enabled;
}

bool tape_player_get_zx_border(void) {
    return s_zx_border;
}

void tape_player_set_watermark_opa(uint8_t percent) {
    s_watermark_opa = (percent <= 100) ? percent : 100;
}

uint8_t tape_player_get_watermark_opa(void) {
    return s_watermark_opa;
}