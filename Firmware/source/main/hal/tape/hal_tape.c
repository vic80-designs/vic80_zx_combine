#include "hal_tape.h"
#include "board_pins.h"

#include "driver/rmt_tx.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "hal_tape";

// Тактовая частота разрешения RMT для Tape OUT.
// 20 МГц: 1 тик = 50 нс. Диапазон duration (15 бит) = до 32767 тиков = 1.64 мс
// — этого хватает ВСЕМ блокам TZX (даже длинным Pulse Seq Speedlock 36032 при
// 40 МГц = 18016 при 20 МГц), поэтому дробление символов НЕ требуется.
// (При 40 МГц лимит был 0.82 мс -> длинные импульсы обрезались.)
#define TAPE_RMT_RES_HZ      20000000
#define TAPE_RMT_MEM_SYMBOLS 64

static rmt_channel_handle_t  s_tx_chan      = NULL;
static rmt_encoder_handle_t  s_copy_encoder = NULL;

// Канал для пищалки
static rmt_channel_handle_t  s_piezo_tx_chan = NULL;
static rmt_encoder_handle_t  s_piezo_copy_encoder = NULL;

// Мьютекс для сериализации операций с RMT-каналами (пищалка/tape): UI-клик
// (play_click) может конкурировать с пересозданием канала в задаче плеера
// (stop_all из LOAD_FILE) — без мьютекса происходит гонка/assert в rmt_transmit.
static SemaphoreHandle_t     s_rmt_mutex = NULL;

static inline void rmt_lock(void)   { if (s_rmt_mutex) xSemaphoreTake(s_rmt_mutex, portMAX_DELAY); }
static inline void rmt_unlock(void) { if (s_rmt_mutex) xSemaphoreGive(s_rmt_mutex); }

static volatile int s_tx_in_flight = 0;
static volatile int s_piezo_in_flight = 0;
static bool s_tape_sound_enabled = true;

// Задача плеера, которую будим при освобождении RMT (вместо polling/сна)
static TaskHandle_t s_player_task = NULL;

void hal_tape_set_player_task(void *task) {
    s_player_task = (TaskHandle_t)task;
}

// ------------------------------------------------------------
// Коллбэк окончания передачи
// ------------------------------------------------------------
static bool IRAM_ATTR on_trans_done_cb(rmt_channel_handle_t chan, 
                                       const rmt_tx_done_event_data_t *edata, 
                                       void *user_ctx) {
    if (s_tx_in_flight > 0) {
        s_tx_in_flight--;
    }
    // Разбудить задачу плеера: RMT освободил место — можно наполнять буферы
    if (s_player_task) {
        BaseType_t hp = pdFALSE;
        vTaskNotifyGiveFromISR(s_player_task, &hp);
        portYIELD_FROM_ISR(hp);
    }
    return false;
}

static bool IRAM_ATTR on_piezo_done_cb(rmt_channel_handle_t chan,
                                       const rmt_tx_done_event_data_t *edata,
                                       void *user_ctx) {
    if (s_piezo_in_flight > 0) {
        s_piezo_in_flight--;
    }
    return false;
}

// ------------------------------------------------------------
// Создание/пересоздание каналов
// ------------------------------------------------------------
static esp_err_t create_tape_channel(void) {
    rmt_tx_channel_config_t tx_cfg = {
        .gpio_num            = PIN_TAPE_OUT,
        .clk_src             = RMT_CLK_SRC_DEFAULT,
        .resolution_hz       = TAPE_RMT_RES_HZ,
        .mem_block_symbols   = 128,
        .trans_queue_depth   = 16,
        .flags = {
            .with_dma = 0,
        },
    };
    esp_err_t err = rmt_new_tx_channel(&tx_cfg, &s_tx_chan);
    if (err != ESP_OK) return err;

    rmt_tx_event_callbacks_t cbs = { .on_trans_done = on_trans_done_cb };
    err = rmt_tx_register_event_callbacks(s_tx_chan, &cbs, NULL);
    if (err != ESP_OK) return err;

    err = rmt_enable(s_tx_chan);
    if (err != ESP_OK) return err;
    return ESP_OK;
}

static esp_err_t create_piezo_channel(void) {
    if (PIN_PIEZO < 0) return ESP_OK;
    rmt_tx_channel_config_t piezo_cfg = {
        .gpio_num            = PIN_PIEZO,
        .clk_src             = RMT_CLK_SRC_DEFAULT,
        .resolution_hz       = TAPE_RMT_RES_HZ,
        .mem_block_symbols   = 48,
        .trans_queue_depth   = 16,
        .flags = {
            .with_dma = 0,
        },
    };
    esp_err_t err = rmt_new_tx_channel(&piezo_cfg, &s_piezo_tx_chan);
    if (err != ESP_OK) return err;

    rmt_tx_event_callbacks_t piezo_cbs = { .on_trans_done = on_piezo_done_cb };
    err = rmt_tx_register_event_callbacks(s_piezo_tx_chan, &piezo_cbs, NULL);
    if (err != ESP_OK) return err;

    err = rmt_enable(s_piezo_tx_chan);
    if (err != ESP_OK) return err;
    return ESP_OK;
}

// ------------------------------------------------------------
// Инициализация
// ------------------------------------------------------------
esp_err_t hal_tape_init(void) {
    if (s_tx_chan) return ESP_OK;

    ESP_LOGI(TAG, "Init RMT TX on GPIO %d", PIN_TAPE_OUT);

    // Мьютекс для сериализации операций с RMT (пищалка/tape).
    if (!s_rmt_mutex) s_rmt_mutex = xSemaphoreCreateMutex();

    // 1. Основной канал (Tape Out)
    esp_err_t err = create_tape_channel();
    if (err != ESP_OK) return err;

    // 2. Канал пищалки (Piezo)
    if (PIN_PIEZO >= 0) {
        ESP_LOGI(TAG, "Init RMT Piezo TX on GPIO %d (no DMA)", PIN_PIEZO);
        err = create_piezo_channel();
        if (err != ESP_OK) return err;
    }

    // Копирующий энкодер (общий, stateless — не привязан к каналу)
    rmt_copy_encoder_config_t copy_cfg = {};
    err = rmt_new_copy_encoder(&copy_cfg, &s_copy_encoder);
    if (err != ESP_OK) return err;
    err = rmt_new_copy_encoder(&copy_cfg, &s_piezo_copy_encoder);
    if (err != ESP_OK) return err;

    ESP_LOGI(TAG, "RMT TX ready");
    return ESP_OK;
}

// ------------------------------------------------------------
// Отправка готового массива импульсов
// ------------------------------------------------------------
esp_err_t hal_tape_send_pulses(rmt_symbol_word_t *symbols, size_t count) {
    if (!symbols || count == 0) return ESP_ERR_INVALID_ARG;

    rmt_lock();
    if (!s_tx_chan) { rmt_unlock(); return ESP_ERR_INVALID_STATE; }

    rmt_transmit_config_t tx_cfg = { .loop_count = 0 };
    esp_err_t err = rmt_transmit(s_tx_chan, s_copy_encoder, symbols, count * sizeof(rmt_symbol_word_t), &tx_cfg);

    if (err == ESP_OK) {
        s_tx_in_flight++;
        // Пищалка (декоративна, БЕЗ DMA): шлём ПОСЛЕ Tape (Tape уже в очереди RMT,
        // поэтому пищалка не влияет на Tape-тайминги). Пропускаем только при
        // заполненной очереди пищалки; лимит поднят (2 -> 6), чтобы реже «глохла».
        if (s_piezo_tx_chan && s_tape_sound_enabled && s_piezo_in_flight < 6) {
            esp_err_t perr = rmt_transmit(s_piezo_tx_chan, s_piezo_copy_encoder,
                                          symbols, count * sizeof(rmt_symbol_word_t), &tx_cfg);
            if (perr == ESP_OK) s_piezo_in_flight++;
        }
    }
    rmt_unlock();
    return err;
}

// ------------------------------------------------------------
// Статус и прерывание
// ------------------------------------------------------------
// Новая функция: сколько чанков сейчас в очереди RMT
int hal_tape_get_in_flight(void) {
    return s_tx_in_flight;
}

// Обновленная функция: RMT занят, если в очереди есть хотя бы один чанк
bool hal_tape_is_busy(void) {
    return s_tx_in_flight > 0;
}

// ------------------------------------------------------------
// ПОЛНАЯ остановка: мгновенная тишина (пересоздание каналов)
// ------------------------------------------------------------
// rmt_disable НЕ очищает очередь транзакций READY (до 16 залитых),
// поэтому после enable звук «доигрывается» секундами.
// Единственный надёжный способ мгновенно оборвать — пересоздать канал
// (rmt_del_channel удаляет очереди). Используется для STOP/PAUSE/SEEK/
// LOAD (команды прерывания). Бесшовный стык блоков (в PLAYING) это НЕ зовёт.
void hal_tape_stop_all(void) {
    rmt_lock();
    if (s_tx_chan) {
        rmt_disable(s_tx_chan);
        rmt_del_channel(s_tx_chan);
        s_tx_chan = NULL;
    }
    if (s_piezo_tx_chan) {
        rmt_disable(s_piezo_tx_chan);
        rmt_del_channel(s_piezo_tx_chan);
        s_piezo_tx_chan = NULL;
    }
    s_tx_in_flight = 0;
    s_piezo_in_flight = 0;

    // Пересоздать оба канала (энкодеры stateless — не трогаем)
    create_tape_channel();
    create_piezo_channel();
    rmt_unlock();
}

void hal_tape_abort(void) {
    hal_tape_stop_all();
}

// ------------------------------------------------------------
// Удержание линии Tape OUT в LOW на время паузы
// ------------------------------------------------------------
// RMT после передачи оставляет последний уровень (обычно HIGH после блока).
// Spectrum во время паузы ожидает тишину (LOW) — иначе не синхронизируется
// на следующем блоке (критично для Speedlock: Batman и др.).
//
// Решение: отправляем поток LOW-символов (level=0) ровно на длительность
// паузы. Последний символ оставляет пин в LOW; когда RMT доиграет — линия
// остаётся LOW. Отправляем батчами по IDLE_BUF_SYMBOLS, чтобы не блокировать
// задачу надолго (плеер всё равно ждёт паузу).
#define IDLE_MAX_DUR       32767   // макс 15-битного duration @ 40 МГц (0.82 мс)
#define IDLE_BUF_SYMBOLS   256

static rmt_symbol_word_t *s_idle_buf_low = NULL;
static rmt_symbol_word_t *s_idle_buf_high = NULL;

void hal_tape_send_idle_low(uint32_t ms) {
    if (!s_tx_chan || ms == 0) return;

    // Сколько символов нужно (каждый держит IDLE_MAX_DUR тиков LOW)
    uint64_t total_ticks = (uint64_t)ms * (TAPE_RMT_RES_HZ / 1000ULL);
    uint64_t need = (total_ticks + IDLE_MAX_DUR - 1) / IDLE_MAX_DUR;
    if (need == 0) need = 1;

    if (!s_idle_buf_low) {
        s_idle_buf_low = heap_caps_malloc(IDLE_BUF_SYMBOLS * sizeof(rmt_symbol_word_t),
                                          MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        if (!s_idle_buf_low) { ESP_LOGE(TAG, "idle buf alloc failed"); return; }
        for (int i = 0; i < IDLE_BUF_SYMBOLS; i++) {
            s_idle_buf_low[i].level0    = 0;
            s_idle_buf_low[i].duration0 = IDLE_MAX_DUR;
            s_idle_buf_low[i].level1    = 1;
            s_idle_buf_low[i].duration1 = 1;   // 1 тик HIGH (не dur=0!)
        }
    }

    rmt_transmit_config_t tx_cfg = { .loop_count = 0 };
    while (need > 0) {
        // Ждём, пока освободится слот в очереди RMT (но не бросаем паузу —
        // заливаем ВСЮ длительность, иначе пауза окажется короче и срыв).
        if (s_tx_in_flight >= 8) { vTaskDelay(1); continue; }
        size_t chunk = (need > IDLE_BUF_SYMBOLS) ? IDLE_BUF_SYMBOLS : (size_t)need;
        esp_err_t err = rmt_transmit(s_tx_chan, s_copy_encoder,
                                     s_idle_buf_low, chunk * sizeof(rmt_symbol_word_t), &tx_cfg);
        if (err == ESP_OK) { s_tx_in_flight++; }
        else break;
        need -= chunk;
    }
}

// Пауза на уровне HIGH (удержание линии вверху). Как и send_idle_low, но
// level=1. Нужна, когда сигнал блока оканчивается на HIGH и загрузчик ждёт
// этот уровень в паузе (Speedlock/Turbo: «широкий импульс» = HIGH-пауза).
void hal_tape_send_idle_high(uint32_t ms) {
    if (!s_tx_chan || ms == 0) return;

    uint64_t total_ticks = (uint64_t)ms * (TAPE_RMT_RES_HZ / 1000ULL);
    uint64_t need = (total_ticks + IDLE_MAX_DUR - 1) / IDLE_MAX_DUR;
    if (need == 0) need = 1;

    if (!s_idle_buf_high) {
        s_idle_buf_high = heap_caps_malloc(IDLE_BUF_SYMBOLS * sizeof(rmt_symbol_word_t),
                                           MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        if (!s_idle_buf_high) { ESP_LOGE(TAG, "idle buf alloc failed"); return; }
        for (int i = 0; i < IDLE_BUF_SYMBOLS; i++) {
            s_idle_buf_high[i].level0    = 1;
            s_idle_buf_high[i].duration0 = IDLE_MAX_DUR;
            s_idle_buf_high[i].level1    = 0;
            s_idle_buf_high[i].duration1 = 1;   // 1 тик LOW (не dur=0!)
        }
    }

    rmt_transmit_config_t tx_cfg = { .loop_count = 0 };
    while (need > 0) {
        if (s_tx_in_flight >= 8) { vTaskDelay(1); continue; }
        size_t chunk = (need > IDLE_BUF_SYMBOLS) ? IDLE_BUF_SYMBOLS : (size_t)need;
        esp_err_t err = rmt_transmit(s_tx_chan, s_copy_encoder,
                                     s_idle_buf_high, chunk * sizeof(rmt_symbol_word_t), &tx_cfg);
        if (err == ESP_OK) { s_tx_in_flight++; }
        else break;
        need -= chunk;
    }
}

// ------------------------------------------------------------
// Немедленно прижать линию Tape OUT к LOW (PAUSE/STOP/меню)
// ------------------------------------------------------------
// После передачи RMT оставляет последний уровень (часто HIGH). В паузе это
// воспринимается Spectrum как фон/активность («полосы»).
//
// ВАЖНО: НЕ отбираем пин у RMT (gpio_reset_pin ломает связь RMT↔пин!).
// Шлём ОДИН короткий LOW-символ (~0.82 мс): линия прижимается к LOW,
// RMT после него останавливается на LOW. НЕ заливаем длинный поток —
// иначе долгое «доигрывание» и залипание навигации.
void hal_tape_idle_low_now(void) {
    if (!s_tx_chan) return;

    // Обрываем текущую передачу (Tape + Piezo).
    hal_tape_abort();

    // Один LOW-символ: level=0 на максимальную длительность (прижать линию).
    static rmt_symbol_word_t low_sym;
    low_sym.level0    = 0;
    low_sym.duration0 = 32767;
    low_sym.level1    = 0;
    low_sym.duration1 = 0;

    rmt_transmit_config_t tx_cfg = { .loop_count = 0 };
    if (rmt_transmit(s_tx_chan, s_copy_encoder, &low_sym,
                     sizeof(rmt_symbol_word_t), &tx_cfg) == ESP_OK) {
        s_tx_in_flight = 1;
    }
}

// ------------------------------------------------------------
// Короткий клик для UI
// ------------------------------------------------------------
void hal_tape_play_click(void) {
    rmt_lock();
    if (!s_piezo_tx_chan || s_tx_in_flight > 0) { rmt_unlock(); return; }

    static rmt_symbol_word_t click_sym[15]; 
    for (int i = 0; i < 15; i++) {
        click_sym[i].level0    = 0;
        click_sym[i].duration0 = 10000; 
        click_sym[i].level1    = 1;
        click_sym[i].duration1 = 10000; 
    }

    rmt_transmit_config_t tx_cfg = { .loop_count = 0 };
    rmt_transmit(s_piezo_tx_chan, s_piezo_copy_encoder, 
                 click_sym, sizeof(click_sym), &tx_cfg);
    rmt_unlock();
}

void hal_tape_set_tape_sound(bool enabled) {
    s_tape_sound_enabled = enabled;
}

bool hal_tape_get_tape_sound(void) {
    return s_tape_sound_enabled;
}