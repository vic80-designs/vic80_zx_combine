#include "hal_storage.h"
#include "board_pins.h"

#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdspi_host.h"
#include "esp_log.h"

#include <dirent.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>

#include <string.h>

#include "ff.h"

static const char *TAG = "hal_storage";

static sdmmc_card_t *s_card = NULL;
static bool          s_mounted = false;

// ------------------------------------------------------------
// Инициализация
// ------------------------------------------------------------
bool hal_storage_init(void) {
    if (s_mounted) {
        ESP_LOGW(TAG, "already mounted");
        return true;
    }

    ESP_LOGI(TAG, "initializing SD card (SPI3, CS=D%d)", PIN_SD_CS);

    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,   // НЕ форматируем при ошибке!
        .max_files              = 5,
        .allocation_unit_size   = 16 * 1024,
    };

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI3_HOST;
    host.max_freq_khz = 20000;   // 20 МГц — надёжно для макетки

    sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_config.gpio_cs = PIN_SD_CS;
    slot_config.host_id = SPI3_HOST;

    esp_err_t ret = esp_vfs_fat_sdspi_mount(
        HAL_STORAGE_MOUNT_POINT,
        &host,
        &slot_config,
        &mount_config,
        &s_card
    );

    if (ret != ESP_OK) {
        if (ret == ESP_FAIL) {
            ESP_LOGE(TAG, "Failed to mount filesystem. "
                          "Card missing or not FAT32?");
        } else {
            ESP_LOGE(TAG, "Failed to initialize card: %s",
                     esp_err_to_name(ret));
        }
        s_card = NULL;
        s_mounted = false;
        return false;
    }

    s_mounted = true;

    // Выводим информацию о карте
    ESP_LOGI(TAG, "SD card mounted at %s", HAL_STORAGE_MOUNT_POINT);
    ESP_LOGI(TAG, "  Name:     %s", s_card->cid.name);
    ESP_LOGI(TAG, "  Type:     %s",
             (s_card->ocr & (1 << 30)) ? "SDHC/SDXC" : "SDSC");
    ESP_LOGI(TAG, "  Speed:    %d kHz", host.max_freq_khz);
    ESP_LOGI(TAG, "  Size:     %llu MB",
             ((uint64_t)s_card->csd.capacity) * s_card->csd.sector_size / (1024 * 1024));

    // Получаем свободное место
    uint64_t total = 0, free_b = 0;
    if (hal_storage_get_info(&total, &free_b)) {
        ESP_LOGI(TAG, "  Total:    %llu MB", total / (1024 * 1024));
        ESP_LOGI(TAG, "  Free:     %llu MB", free_b / (1024 * 1024));
    }
    
    // Volume label
    char label[16];
    if (hal_storage_get_volume_label(label, sizeof(label))) {
        ESP_LOGI(TAG, "  Label:    %s", label);
    }
    
    return true;
}

// ------------------------------------------------------------
// Размонтирование
// ------------------------------------------------------------
void hal_storage_deinit(void) {
    if (!s_mounted) return;

    esp_vfs_fat_sdcard_unmount(HAL_STORAGE_MOUNT_POINT, s_card);
    s_card = NULL;
    s_mounted = false;

    ESP_LOGI(TAG, "SD card unmounted");
}

// ------------------------------------------------------------
// Статус
// ------------------------------------------------------------
bool hal_storage_is_mounted(void) {
    return s_mounted;
}

// ------------------------------------------------------------
// Информация о свободном месте
// ------------------------------------------------------------
bool hal_storage_get_info(uint64_t *total_bytes, uint64_t *free_bytes) {
    if (!s_mounted) return false;

    uint64_t total = 0, free_b = 0;
    esp_err_t err = esp_vfs_fat_info(HAL_STORAGE_MOUNT_POINT, &total, &free_b);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_vfs_fat_info failed: %s", esp_err_to_name(err));
        return false;
    }

    if (total_bytes) *total_bytes = total;
    if (free_bytes)  *free_bytes = free_b;
    return true;
}

void hal_storage_list_dir(const char *path) {
    if (!s_mounted) {
        ESP_LOGW(TAG, "not mounted");
        return;
    }

    DIR *dir = opendir(path);
    if (!dir) {
        ESP_LOGE(TAG, "failed to open dir: %s", path);
        return;
    }

    ESP_LOGI(TAG, "=== Listing: %s ===", path);

    struct dirent *entry;
    int count = 0;
    while ((entry = readdir(dir)) != NULL) {
        // Пропускаем . и ..
        if (entry->d_name[0] == '.') continue;

        // Определяем, папка это или файл
        char fullpath[512];
        snprintf(fullpath, sizeof(fullpath), "%s/%s", path, entry->d_name);

        struct stat st;
        if (stat(fullpath, &st) == 0) {
            if (S_ISDIR(st.st_mode)) {
                ESP_LOGI(TAG, "  [DIR]  %s", entry->d_name);
            } else {
                ESP_LOGI(TAG, "  [FILE] %s (%ld bytes)",
                         entry->d_name, (long)st.st_size);
            }
        } else {
            ESP_LOGI(TAG, "  ?      %s", entry->d_name);
        }
        count++;
    }

    closedir(dir);
    ESP_LOGI(TAG, "=== Total: %d entries ===", count);
}

// ------------------------------------------------------------
// Компаратор для qsort: папки вверх, потом файлы, внутри — по алфавиту
// ------------------------------------------------------------
static int entry_cmp(const void *a, const void *b) {
    const hal_storage_entry_t *ea = (const hal_storage_entry_t *)a;
    const hal_storage_entry_t *eb = (const hal_storage_entry_t *)b;

    // Папки — вперёд
    if (ea->is_dir != eb->is_dir) {
        return ea->is_dir ? -1 : 1;
    }

    // Внутри группы — по имени (регистронезависимо)
    const char *na = ea->name;
    const char *nb = eb->name;
    while (*na && *nb) {
        unsigned char ca = (unsigned char)*na;
        unsigned char cb = (unsigned char)*nb;
        // Приведение ASCII к нижнему регистру
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return (int)ca - (int)cb;
        na++; nb++;
    }
    return (int)(unsigned char)*na - (int)(unsigned char)*nb;
}

// ------------------------------------------------------------
// Получить список элементов директории в массив
// ------------------------------------------------------------
int hal_storage_list(const char *path, hal_storage_entry_t *out, size_t max_entries) {
    if (!s_mounted || !out || max_entries == 0) return -1;

    DIR *dir = opendir(path);
    if (!dir) {
        ESP_LOGW(TAG, "opendir failed: %s", path);
        return -1;
    }

    int count = 0;
    struct dirent *entry;

    while ((entry = readdir(dir)) != NULL && count < (int)max_entries) {
        // Пропускаем . и ..
        if (entry->d_name[0] == '.') continue;

        // Пропускаем системную папку Windows
        if (strcmp(entry->d_name, "System Volume Information") == 0) continue;

        // Получаем полный путь
        char fullpath[512];
        snprintf(fullpath, sizeof(fullpath), "%s/%s", path, entry->d_name);

        struct stat st;
        if (stat(fullpath, &st) != 0) continue;

        // Заполняем запись
        strncpy(out[count].name, entry->d_name, HAL_STORAGE_MAX_NAME - 1);
        out[count].name[HAL_STORAGE_MAX_NAME - 1] = '\0';
        out[count].is_dir = S_ISDIR(st.st_mode);
        out[count].size   = (size_t)st.st_size;
        count++;
    }
    
    // Сортируем результаты
    if (count > 1) {
        qsort(out, count, sizeof(hal_storage_entry_t), entry_cmp);
    }

    closedir(dir);
    return count;
}

// ------------------------------------------------------------
// Прочитать volume label
// ------------------------------------------------------------
bool hal_storage_get_volume_label(char *out, size_t out_size) {
    if (!s_mounted || !out || out_size < 12) return false;

    TCHAR label[16] = {0};
    FRESULT res = f_getlabel("0:", label, NULL);

    if (res != FR_OK) {
        ESP_LOGW(TAG, "f_getlabel failed (%d)", res);
        return false;
    }

    strncpy(out, (const char *)label, out_size - 1);
    out[out_size - 1] = '\0';
    return true;
}