#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// ============================================================
// Общий интерфейс источников ленты (TAP, TZX, БК, ...)
// ============================================================

#define TAPE_MAX_BLOCKS   2048    // реальные файлы до ~600 блоков (Savage=594); с запасом
#define TAPE_NAME_MAX     32      // имя блока / Text (0x30) / Group (0x21)
#define TAPE_PATH_MAX     512

// ---- Тип физического блока ----
typedef enum {
    TAPE_BLOCK_HDR,   // заголовок (описывает файл)
    TAPE_BLOCK_DAT,   // данные (payload)
} tape_block_kind_t;

// ---- Тип header-блока (только для TAPE_BLOCK_HDR) ----
typedef enum {
    TAPE_HDR_PROGRAM    = 0x00,   // BASIC
    TAPE_HDR_NUM_ARRAY  = 0x01,   // числовой массив
    TAPE_HDR_CHAR_ARRAY = 0x02,   // символьный массив
    TAPE_HDR_CODE       = 0x03,   // машинный код
    TAPE_HDR_UNKNOWN    = 0xFF,
} tape_hdr_type_t;

// ------------------------------------------------------------
// Тайминги блока (в тиках RMT @ 40 МГц)
// ------------------------------------------------------------
// Это ключевое нововведение для универсальности.
// Для TAP здесь будут стандартные значения (2168, 667...).
// Для TZX парсер запишет сюда данные из Turbo-блоков.
// ------------------------------------------------------------
typedef struct {
    uint16_t pilot_pulses;  // Количество импульсов пилота (например, 4032)
    uint32_t pilot_len;     // Длительность полуволны пилота (тиков; до ~374000)
    uint32_t sync1_len;     // Длительность первого синхроимпульса (тиков)
    uint32_t sync2_len;     // Длительность второго синхроимпульса (тиков)
    uint32_t bit0_len;      // Длительность полуволны для бита "0" (тиков)
    uint32_t bit1_len;      // Длительность полуволны для бита "1" (тиков)
} tape_timing_t;

// ------------------------------------------------------------
// МЕТАДАННЫЕ БЛОКА (только для UI/информации, НЕ для движка).
// Формат-независимая «аннотация»: имя, тип, параметры.
// Движок эти поля НЕ использует — парсер заполняет, UI отображает.
// Поле `aux` — запас под специфику новых форматов (без переделки структуры).
// ------------------------------------------------------------
typedef struct {
    tape_block_kind_t kind;                 // HDR/DAT (для отображения)
    tape_hdr_type_t   hdr_type;             // PRG/BYT/NUM/CHR
    char              name[TAPE_NAME_MAX];  // имя блока
    uint32_t          length;               // длина полезной нагрузки (0x15/0x18/0x19 — до сотен КБ)
    uint16_t          param1;               // PRG: LINE; CODE: адрес загрузки
    uint16_t          param2;               // CODE: длина; NUM/CHAR: имя переменной
    uint16_t          aux;                  // запас для будущих форматов
} tape_meta_t;

// ------------------------------------------------------------
// ТИП ШАГА (навигация). Разделяет «звук» и «управление».
// ВАЖНО: НЕ конфликтует с tape_cmd_t (команды плеера) — другое имя (step).
// ------------------------------------------------------------
typedef enum {
    TAPE_STEP_PLAY = 0,    // обычный звуковой блок (Tone/Seq/Data)
    TAPE_STEP_LOOP_START,  // 0x24 — начало цикла (loop_count = повторов)
    TAPE_STEP_LOOP_END,    // 0x25 — конец цикла (прыжок назад по стеку)
    TAPE_STEP_JUMP,        // 0x23 — прыжок (jump_offset, блоков вперёд/назад)
    TAPE_STEP_GROUP_START, // 0x21 — начало группы (трека), имя в meta.name
    TAPE_STEP_GROUP_END,   // 0x22 — конец группы
    TAPE_STEP_PAUSE,       // 0x20 с pause=0 — «стоп-мотор» (пауза плеера)
    TAPE_STEP_CALL,        // 0x26 — подпрограмма
    TAPE_STEP_RETURN,      // 0x27 — возврат
    TAPE_STEP_SELECT,      // 0x28 — выбор (пока: авто-первый селект)
    // Служебный блок-заглушка: существует только для того, чтобы ИНДЕКСЫ блоков
    // совпадали с TZX-нумерацией (offset'ы 0x26/0x28 считают ВСЕ блоки, включая
    // служебные). Плеер его «проматывает», UI не показывает.
    TAPE_STEP_IGNORE,      // 0x30/0x31/0x32/0x33/0x35/0x2A/0x2B и т.п.
} tape_step_t;

// ------------------------------------------------------------
// ОДИН ШАГ ВОСПРОИЗВЕДЕНИЯ (универсальная «команда» движку).
// Разделение: движковые поля (что/как играть) + meta (для UI).
// ------------------------------------------------------------
typedef struct {
    // ===== УПРАВЛЕНИЕ (навигация) =====
    tape_step_t step;             // тип шага (по умолчанию PLAY)

    // ===== ДВИЖКОВЫЕ (универсальные) =====
    tape_timing_t timing;         // пилот/синк/биты (для структурных блоков)

    uint16_t *pulse_seq;          // Pulse Sequence (0x13/0x15): готовые длительности полуволн
    uint32_t  pulse_seq_len;      // число полуволн (может быть > 65535 — 0x19)
    uint8_t   pulse_seq_start_level; // начальный уровень последовательности (0=LOW, 1=HIGH)

    uint32_t  payload_offset;     // смещение payload в файле
    uint32_t  payload_length;     // длина payload

    uint8_t   flag_byte;          // 0x00 (HDR) / 0xFF (DAT) — первый байт TAP/TZX блока
    bool      has_flag;           // есть ли flag-байт (0x10/0x11 — да, 0x14 — нет)
    uint8_t   used_bits;          // число валидных бит в последнем байте (8 или <8)
    uint8_t   direct;             // Direct Recording (0x15): биты payload = УРОВНИ сигнала,
                                  // длительность каждого = bit0_len (== bit1_len). 0/1.

    uint32_t  pause_ms_after;     // пауза после блока
    bool      use_ui_pause;       // пауза берётся из UI (TAP), а не из файла

    // --- Навигация (Loop/Jump/Call) ---
    int32_t   jump_offset;        // для TAPE_STEP_JUMP: смещение в блоках (+/-)
    uint16_t  loop_count;         // для TAPE_STEP_LOOP_START: число повторов

    // Для TAPE_STEP_CALL (0x26): N подпрограмм (смещения в БЛОКАХ, relative
    // к этому блоку). Массив в PSRAM; освобождается вместе с pulse_seq.
    int16_t  *call_offsets;       // 0x26: массив смещений (в блоках)
    uint16_t  call_count;         // 0x26: число смещений (N)

    // Для TAPE_STEP_SELECT (0x28): N вариантов выбора (offset в БЛОКАХ, relative
    // к этому блоку) + текстовые метки. Массивы в PSRAM (освобождаются вместе
    // с pulse_seq). При выборе вариант i → переход на idx + select_offsets[i].
    int16_t  *select_offsets;     // 0x28: массив смещений (в блоках)
    char     *select_names;       // 0x28: упакованные имена (по TAPE_NAME_MAX на вариант)
    uint16_t  select_count;       // 0x28: число вариантов (N)

    // --- Служебное (для UI-подписей) ---
    uint8_t   tzx_id;             // исходный TZX-ID блока (для различия IGNORE-типов)
    uint8_t   signal_level;       // 0x2B: уровень сигнала (0=Low, 1=High)

    // ===== МЕТАДАННЫЕ (для UI) =====
    tape_meta_t meta;
} tape_block_t;

// ---- Разобранный файл ----
typedef struct {
    char          path[TAPE_PATH_MAX];
    uint32_t      file_size;
    int           count;
    tape_block_t  blocks[TAPE_MAX_BLOCKS];
} tape_info_t;

// ============================================================
// СИСТЕМЫ (архитектура мультиплатформенности — «задел на будущее»)
// ============================================================
// Формат (напр. TZX) может быть КРОСС-платформенным, а может быть под
// КОНКРЕТНУЮ систему (напр. TAP/ZX vs TAP/C64, .rk/Радио-86РК, .bk/БК).
//
// Модель:
//   • Система выбирается в НАСТРОЙКАХ (явно, НЕ авто-детект по файлу!).
//   • Каждый парсер декларирует маску `systems` — «под какие системы годится».
//   • `tape_get_source(ext, sys)` выбирает парсер: ext совпал И (systems & sys).
//   • `open(path, info, sys)` — парсер адаптируется (мультисистемный — switch(sys);
//     односистемный — sys игнорирует).
//
// Маска — uint32_t (до 32 систем, расширяется добавлением #define, 1 строка).
// ============================================================
typedef uint32_t tape_systems_t;

#define TAPE_SYS_ZX         (1u << 0)   // ZX Spectrum (вкл. клоны: Pentagon/Scorpion/Ленинград)
#define TAPE_SYS_ZX81       (1u << 1)   // ZX81
#define TAPE_SYS_C64        (1u << 2)   // Commodore 64 (+ Plus/4, C16)
#define TAPE_SYS_CPC        (1u << 3)   // Amstrad CPC (+6128)
#define TAPE_SYS_MSX        (1u << 4)   // MSX / MSX2
#define TAPE_SYS_RK86       (1u << 5)   // Радио-86РК
#define TAPE_SYS_BK         (1u << 6)   // БК-0010 / БК-0011
#define TAPE_SYS_SPECIALIST (1u << 7)   // Специалист
#define TAPE_SYS_ORION      (1u << 8)   // Орион-128
#define TAPE_SYS_KORVET     (1u << 9)   // Корвет
// ... (до 32; добавление — новый #define)

// Текущая система по умолчанию (v1.0.0 — только ZX).
#define TAPE_SYS_DEFAULT    TAPE_SYS_ZX

// ---- Интерфейс бэкенда ----
typedef struct tape_source_s {
    const char       *name;     // "TAP", "TZX", "RK"
    const char       *ext;      // ".tap", ".tzx", ".rk"
    tape_systems_t    systems;  // маска систем, под которые парсер годится
    // sys — выбранная система (парсер мультисистемный адаптируется; односист. игнор).
    int (*open)(const char *path, tape_info_t *info, tape_systems_t sys);
} tape_source_t;

// ---- Публичный API ----
// sys — выбранная система (TAPE_SYS_*). Для парсера односистемного — игнорируется.
int tape_open(const char *path, tape_info_t *info, tape_systems_t sys);
// Выбрать бэкенд по пути+системе (ext совпал И (systems & sys)).
const tape_source_t* tape_source_get(const char *path, tape_systems_t sys);
const char* tape_hdr_type_str(tape_hdr_type_t type);

#ifdef __cplusplus
}
#endif