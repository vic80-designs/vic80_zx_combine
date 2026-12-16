#pragma once

#include "lvgl.h"

// ============================================================
// Иконки файлового браузера
// ============================================================
// Все — 32x32, RGB565A8 (с прозрачностью)
// Сгенерированы через LVGL Image Converter из Bootstrap Icons
// ============================================================

LV_IMAGE_DECLARE(icon_folder);   // папка
LV_IMAGE_DECLARE(icon_tape);     // кассета (.tap, .tzx)
LV_IMAGE_DECLARE(icon_disk);     // дискета (.trd, .scl, .fdi)
LV_IMAGE_DECLARE(icon_zip);      // ZIP-архив
LV_IMAGE_DECLARE(icon_file);     // обычный файл

// --- Кнопки плеера ---
LV_IMAGE_DECLARE(icon_btn_prev);
LV_IMAGE_DECLARE(icon_btn_play);
LV_IMAGE_DECLARE(icon_btn_pause);
LV_IMAGE_DECLARE(icon_btn_stop);
LV_IMAGE_DECLARE(icon_btn_next);
LV_IMAGE_DECLARE(icon_btn_rec);
LV_IMAGE_DECLARE(icon_btn_eject);

// ============================================================
// Иконки громкости
// ============================================================
LV_IMAGE_DECLARE(icon_vol_mute);
LV_IMAGE_DECLARE(icon_vol_low);
LV_IMAGE_DECLARE(icon_vol_med);
LV_IMAGE_DECLARE(icon_vol_high);

// --- Иконки яркости ---
LV_IMAGE_DECLARE(icon_bright_low);
LV_IMAGE_DECLARE(icon_bright_med);
LV_IMAGE_DECLARE(icon_bright_high);