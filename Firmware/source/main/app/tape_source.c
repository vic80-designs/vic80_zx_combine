#include "tape_source.h"
#include "tap_parser.h"      // для tap_get_source()
#include "tzx_parser.h"

#include "esp_log.h"
#include <string.h>
#include <strings.h>         // strcasecmp

static const char *TAG = "tape_src";

// ============================================================
// Реестр бэкендов
// ============================================================
// Чтобы добавить новый формат — добавить сюда getter.
// ============================================================
extern const tape_source_t* tap_get_source(void);
extern const tape_source_t* tzx_get_source(void);
// extern const tape_source_t* bk_get_source(void);    // ← потом

static const tape_source_t* (*const s_getters[])(void) = {
    tap_get_source,
    tzx_get_source,
    // bk_get_source,
    NULL,
};

// ------------------------------------------------------------
// Поиск бэкенда по расширению файла + системе
// ------------------------------------------------------------
// Выбираем парсер, у которого ext совпадает И (systems & sys).
// Если sys == 0 — не фильтруем по системам (для служебных вызовов).
const tape_source_t* tape_source_get(const char *path, tape_systems_t sys) {
    if (!path) return NULL;

    const char *dot = strrchr(path, '.');
    if (!dot) return NULL;

    for (int i = 0; s_getters[i]; i++) {
        const tape_source_t *src = s_getters[i]();
        if (!src || !src->ext) continue;
        if (strcasecmp(dot, src->ext) != 0) continue;
        if (sys != 0 && (src->systems & sys) == 0) continue;   // не подходит по системе
        return src;
    }
    return NULL;
}

// ------------------------------------------------------------
// Открыть файл подходящим бэкендом (по пути + системе)
// ------------------------------------------------------------
int tape_open(const char *path, tape_info_t *info, tape_systems_t sys) {
    if (!path || !info) return -1;

    const tape_source_t *src = tape_source_get(path, sys);
    if (!src) {
        ESP_LOGW(TAG, "No backend for: %s (sys=0x%X)", path, (unsigned)sys);
        return -1;
    }

    ESP_LOGI(TAG, "Using backend: %s (sys=0x%X)", src->name, (unsigned)sys);
    return src->open(path, info, sys);
}

// ------------------------------------------------------------
// Строка типа header'а (для UI)
// ------------------------------------------------------------
const char* tape_hdr_type_str(tape_hdr_type_t type) {
    switch (type) {
        case TAPE_HDR_PROGRAM:    return "PRG";
        case TAPE_HDR_NUM_ARRAY:  return "NUM";
        case TAPE_HDR_CHAR_ARRAY: return "CHR";
        case TAPE_HDR_CODE:       return "BYT";
        default:                  return "?";
    }
}