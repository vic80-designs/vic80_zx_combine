#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// ============================================================
// Экран Tape Player (виртуальный кассетник)
// ============================================================

// Показать плеер с указанным файлом-образом (.tap).
// Если file_path == NULL — показать пустой плеер ("NO TAPE").
void screen_tape_player_show(const char *file_path);

#ifdef __cplusplus
}
#endif