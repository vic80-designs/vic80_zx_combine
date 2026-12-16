#include "tap_parser.h"

#include "esp_log.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "tap_parser";


// Вспомогательная функция для заполнения стандартных таймингов TAP
static void set_standard_tap_timing(tape_block_t *b) {
    if (b->meta.kind == TAPE_BLOCK_HDR) {
        b->timing.pilot_pulses = 4032;
    } else {
        b->timing.pilot_pulses = 1612;
    }
    b->timing.pilot_len = 12388;
    b->timing.sync1_len = 3811;
    b->timing.sync2_len = 4200;
    b->timing.bit0_len  = 4885;
    b->timing.bit1_len  = 9771;
}

// ------------------------------------------------------------
// Парсинг TAP-файла
// ------------------------------------------------------------
// Физическая модель: каждый блок (HDR или DAT) — отдельная запись.
// HDR: 19 байт: flag(0x00) + type + name[10] + length + p1 + p2 + checksum
// DAT: flag(0xFF) + данные + checksum
// ------------------------------------------------------------
static int tap_open(const char *path, tape_info_t *info, tape_systems_t sys) {
    (void)sys;   // TAP/ZX — односистемный (sys игнорируется).
    if (!path || !info) return -1;

    memset(info, 0, sizeof(tape_info_t));
    snprintf(info->path, TAPE_PATH_MAX, "%s", path);

    FILE *fp = fopen(path, "rb");
    if (!fp) {
        ESP_LOGE(TAG, "fopen failed: %s", path);
        return -1;
    }

    fseek(fp, 0, SEEK_END);
    info->file_size = (uint32_t)ftell(fp);
    fseek(fp, 0, SEEK_SET);

    ESP_LOGI(TAG, "TAP: %s (%u bytes)", path, (unsigned)info->file_size);

    uint32_t pos       = 0;
    int      block_idx = 0;

    while (pos + 2 <= info->file_size && block_idx < TAPE_MAX_BLOCKS) {
        if (fseek(fp, (long)pos, SEEK_SET) != 0) break;

        // --- Читаем length (2 байта, little-endian) ---
        uint8_t len_bytes[2];
        if (fread(len_bytes, 1, 2, fp) != 2) break;

        uint16_t block_len   = (uint16_t)(len_bytes[0] | (len_bytes[1] << 8));
        uint32_t block_start = pos + 2;   // где начинается flag

        if (block_len < 2) break;
        if (block_start + block_len > info->file_size) break;

        // --- Читаем flag ---
        uint8_t flag;
        if (fread(&flag, 1, 1, fp) != 1) break;

        tape_block_t *b = &info->blocks[block_idx];
        memset(b, 0, sizeof(tape_block_t));

        // Движковые поля (универсальные)
        b->payload_offset = block_start + 1;   // после flag
        b->payload_length = block_len - 2;     // минус flag + checksum
        b->flag_byte      = flag;
        b->has_flag       = true;              // TAP-блоки всегда с flag
        b->used_bits      = 8;

        if (flag == 0x00 && block_len >= 19) {
            // ===== HDR =====
            b->meta.kind = TAPE_BLOCK_HDR;

            uint8_t header[19];
            if (fseek(fp, (long)block_start, SEEK_SET) != 0) break;
            if (fread(header, 1, 19, fp) != 19) break;

            b->meta.hdr_type = (tape_hdr_type_t)header[1];

            // Имя: 10 символов, space-padded, обрезаем хвостовые пробелы
            memcpy(b->meta.name, &header[2], 10);
            b->meta.name[10] = '\0';
            for (int i = 9; i >= 0 && b->meta.name[i] == ' '; i--) {
                b->meta.name[i] = '\0';
            }

            b->meta.length = (uint16_t)(header[12] | (header[13] << 8));
            b->meta.param1 = (uint16_t)(header[14] | (header[15] << 8));
            b->meta.param2 = (uint16_t)(header[16] | (header[17] << 8));

            ESP_LOGI(TAG, "  [%d] HDR '%s' (%s) len=%u p1=0x%04X p2=0x%04X",
                     block_idx, b->meta.name, tape_hdr_type_str(b->meta.hdr_type),
                     b->meta.length, b->meta.param1, b->meta.param2);

        } else if (flag == 0xFF) {
            // ===== DAT =====
            b->meta.kind = TAPE_BLOCK_DAT;
            b->meta.length = (uint16_t)b->payload_length;

            ESP_LOGI(TAG, "  [%d] DAT %u bytes",
                     block_idx, (unsigned)b->payload_length);

        } else {
            // Неизвестный flag — пропускаем блок
            ESP_LOGW(TAG, "  [%d] Unknown flag 0x%02X, skip",
                     block_idx, flag);
            pos = block_start + block_len;
            continue;
        }

        set_standard_tap_timing(b);
        
        block_idx++;
        pos = block_start + block_len;
    }

    fclose(fp);
    info->count = block_idx;

    // ===== rc7: Логика пауз для TAP =====
    // В TAP паузы в файле нет — после КАЖДОГО блока применяется настройка из UI
    // (s_pause_ms). Это относится и к стыку HDR→DAT: при воспроизведении пауза
    // слышна между всеми физическими блоками.
    for (int i = 0; i < info->count; i++) {
        info->blocks[i].use_ui_pause = true;
    }

    ESP_LOGI(TAG, "Parsed %d physical blocks", info->count);
    return 0;
}

// ------------------------------------------------------------
// Регистрация бэкенда
// ------------------------------------------------------------
static const tape_source_t s_tap_source = {
    .name = "TAP",
    .ext  = ".tap",
    .systems = TAPE_SYS_ZX,   // TAP/ZX (для C64 — отдельный парсер tap_c64)
    .open = tap_open,
};

const tape_source_t* tap_get_source(void) {
    return &s_tap_source;
}
