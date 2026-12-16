#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "tape_source.h"

#ifdef __cplusplus
extern "C" {
#endif

// ------------------------------------------------------------
// Состояния плеера
// ------------------------------------------------------------
typedef enum {
    TAPE_STATE_STOPPED = 0,
    TAPE_STATE_PLAYING,
    TAPE_STATE_WAITING,
    TAPE_STATE_PAUSED,
    // На будущее:
    // TAPE_STATE_RECORDING,
    // TAPE_STATE_REC_WAITING,
} tape_state_t;

// ------------------------------------------------------------
// Команды для задачи-плеера
// ------------------------------------------------------------
typedef enum {
    TAPE_CMD_PLAY = 0,
    TAPE_CMD_PAUSE,
    TAPE_CMD_STOP,
    TAPE_CMD_NEXT,
    TAPE_CMD_PREV,
    TAPE_CMD_LOAD_FILE,   // Загрузить новый файл (path в payload)
    TAPE_CMD_SEEK_BLOCK,  // Перейти на конкретный блок (int в payload)
    TAPE_CMD_SELECT,      // 0x28: выбран селект с индексом block_index (UI)
} tape_cmd_t;

// Полезная нагрузка команды (если нужен аргумент)
typedef struct {
    tape_cmd_t cmd;
    union {
        char path[512];
        int block_index;
    } arg;
} tape_cmd_msg_t;

// ------------------------------------------------------------
// Статус плеера (читается из UI)
// ------------------------------------------------------------
// volatile — чтобы UI (LVGL) видел актуальные данные,
// а задача-плеер их обновляла.
typedef struct {
    volatile tape_state_t state;
    volatile int          current_block;
    volatile int          ui_block;           // блок, который СЕЙЧАС звучит (для UI/окна/бара)
    volatile int          total_blocks;
    volatile uint32_t     block_progress_pct; // 0..100
    volatile uint32_t     total_progress_pct; // 0..100
} tape_status_t;

// ------------------------------------------------------------
// Инициализация и управление (из UI)
// ------------------------------------------------------------
// Инициализирует очередь и запускает задачу-плеер.
esp_err_t tape_player_init(void);

// Отправить команду плееру (неблокирующе).
esp_err_t tape_player_send_cmd(tape_cmd_t cmd, const char *path, int block_index);

// Получить текущий статус (для прогресс-баров).
void tape_player_get_status(tape_status_t *out_status);

// Настройки (пока просто глобальная переменная, потом в NVS)
void tape_player_set_pause_ms(uint32_t pause_ms);
uint32_t tape_player_get_pause_ms(void);

// Получить информацию о загруженном файле (для модалки)
void tape_player_get_info(tape_info_t *out_info);

// Управление громкостью (0..100)
void tape_player_set_volume(uint8_t vol);
uint8_t tape_player_get_volume(void);

// Воспроизвести клик UI (только если плеер не играет)
void tape_player_play_click(void);

// Переключение Mute (запоминает предыдущую громкость)
void tape_player_toggle_mute(void);

// Управление звуками интерфейса (клики)
void tape_player_set_ui_sound(bool enabled);
bool tape_player_get_ui_sound(void);

// Обертки для управления звуком ленты из UI
void tape_player_set_tape_sound(bool enabled);
bool tape_player_get_tape_sound(void);

void tape_player_set_zx_border(bool enabled);
bool tape_player_get_zx_border(void);

// Прозрачность watermark в браузере (0..100 %, 0 = выкл.)
void tape_player_set_watermark_opa(uint8_t percent);
uint8_t tape_player_get_watermark_opa(void);

#ifdef __cplusplus
}
#endif