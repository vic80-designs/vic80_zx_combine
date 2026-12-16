#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ============================================================
// HAL для SD-карты (SPI + FATFS)
// ============================================================

#define HAL_STORAGE_MOUNT_POINT "/sdcard"

// Инициализация SD-карты и монтирование FATFS.
// Возвращает true, если карта смонтирована.
bool hal_storage_init(void);

// Размонтировать и освободить ресурсы
void hal_storage_deinit(void);

// Смонтирована ли карта
bool hal_storage_is_mounted(void);

// Информация о карте: общий объём и свободное место (в байтах).
// Возвращает true, если удалось получить.
bool hal_storage_get_info(uint64_t *total_bytes, uint64_t *free_bytes);

// Прочитать volume label (имя диска в FAT, заданное при форматировании)
// out должен быть минимум 16 байт
bool hal_storage_get_volume_label(char *out, size_t out_size);

// Вывести список файлов в директории (для теста)
void hal_storage_list_dir(const char *path);

// ------------------------------------------------------------
// Информация об одном элементе директории
// ------------------------------------------------------------
#define HAL_STORAGE_MAX_NAME  128

typedef struct {
    char   name[HAL_STORAGE_MAX_NAME];
    bool   is_dir;
    size_t size;
} hal_storage_entry_t;

// Заполняет массив элементов директории. Возвращает количество
// элементов (>=0) или -1 при ошибке.
// max_entries — сколько поместится в out.
int hal_storage_list(const char *path, hal_storage_entry_t *out, size_t max_entries);

#ifdef __cplusplus
}
#endif