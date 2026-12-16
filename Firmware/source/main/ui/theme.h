#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

// ============================================================
// Глобальная тема ZX Combine
// ============================================================
//
// ЕДИНЫЙ источник палитры UI. Магические hex-числа в UI-коде запрещены —
// используем эти именованные константы (даже для «одноразовых» цветов).
// Имена — семантические: если значение одно, но контекст разный — разные имена
// (напр. THEME_COLOR_BAR_TEXT и CASS_INK оба 0x202020, но живут в разных «мирах»:
//  текст на UI-полосах vs обводки/текст на рисунке кассеты).

// --- Основные цвета экрана ---
#define THEME_COLOR_BG          0xE8E8E8   // фон экрана — светло-серый
#define THEME_COLOR_TEXT        0x000000   // основной текст — чёрный
#define THEME_COLOR_PATH        0x0000A0   // путь/крошки/заголовки — синий
#define THEME_COLOR_ICON        0xFFD000   // акцент темы — жёлтый

// --- Полосы (верхняя с крошками, нижняя со статусом) ---
#define THEME_COLOR_STATUSBAR   0xC8C8C8   // фон полос — заметно темнее фона
#define THEME_COLOR_BAR_TEXT    0x202020   // текст на полосах — почти чёрный

// --- Кнопки ---
#define THEME_COLOR_PRESSED     0xA0C0E0   // подсветка нажатия
#define THEME_COLOR_BTN_BG      0x909090   // фон Back-кнопки
#define THEME_COLOR_BTN_TEXT    0xFFFFFF   // текст Back-кнопки

// --- Иконки в активном состоянии ---
#define THEME_COLOR_ICON_ACTIVE 0xFFB000   // жёлтые иконки громкости/яркости

// --- Модалки / оверлеи ---
#define THEME_COLOR_SCRIM       0x000000   // затемнение фона модалки (с OPA)
#define THEME_COLOR_PANEL       0xF0F0F0   // фон панели модалки
#define THEME_COLOR_PANEL_BORDER 0x606060  // бордер панели модалки/кнопок
#define THEME_COLOR_LIST_ITEM   0xD0D0D0   // обычный пункт списка (модалка блоков)
#define THEME_COLOR_LIST_CURRENT 0x80C0FF  // текущий пункт списка (подсветка)
#define THEME_COLOR_LIST_PRESSED 0xA0A0A0  // пункт списка при нажатии

// --- Служебные / статусные ---
#define THEME_COLOR_DANGER      0xC03030   // красный крестик закрытия
#define THEME_COLOR_OK          0x00A040   // зелёный (Start Calibration, индикатор)
#define THEME_COLOR_MUTED       0x808080   // приглушённый (крошки «...», «(empty)»)
#define THEME_COLOR_DISABLED    0xA0A0A0   // недоступные элементы браузера
#define THEME_COLOR_NEUTRAL     0x606060   // нейтральный серый (файл без типа)

// --- Кнопка About (выделяется среди серых Back и синих меню). ---
#define THEME_COLOR_ABOUT        0xE02020   // красный (выбран архитектором)
#define THEME_COLOR_ABOUT_PRESSED 0xFF6060  // подсветка нажатия (светлее)

// ============================================================
// Палитра «рисунка» кассеты (декоративные элементы плеера).
// Отдельный «мир»: не UI-палитра, а имитация корпуса кассеты.
// ============================================================
#define CASS_BODY_BG            0xE8E0C8   // корпус кассеты (бежевый)
#define CASS_STICKER_BG         0xD8C8A0   // фон стикера
#define CASS_STICKER_FLASH      0xFFE000   // вспышка стикера (при смене блока)
#define CASS_INK                0x202020   // обводки/линии/текст на кассете
#define CASS_REEL_BG            0x606060   // тело катушки
#define CASS_WINDOW_BG          0x303028   // окно кассеты (тёмное)
#define CASS_TAPE_WOUND         0xA04828   // намотка ленты (тёмно-рыжая)
#define CASS_TAPE_SPAN          0xD07050   // перемычка ленты (светло-рыжая)
#define CASS_HOLE_BG            0xB8D0C0   // отверстия в корпусе
#define CASS_SCREW_BG           0x404040   // винт
#define CASS_SCREW_SLOT         0xB8B8B8   // прорезь винта
#define CASS_CTRL_BTN_BG        0xB0B0B0   // кнопка управления (фон)
#define CASS_CTRL_BTN_PRESSED   0x808080   // кнопка управления (нажатие)
#define CASS_BAR_BG             0x808080   // дорожка прогресс-бара
#define CASS_BAR_BLOCK          0x00A040   // прогресс блока (зелёный)
#define CASS_BAR_TOTAL          0x4040C0   // прогресс всего файла (синий)

// ============================================================
// Цветовая кодировка типов файлов в браузере (реcolor иконок).
// ============================================================
#define BROWSER_TINT_FOLDER     0xFFB000   // папка (жёлтая)
#define BROWSER_TINT_TAP        0x0040E0   // .tap
#define BROWSER_TINT_TZX        0x008020   // .tzx
#define BROWSER_TINT_TRD        0xE00000   // .trd
#define BROWSER_TINT_SCL        0xFF8000   // .scl
#define BROWSER_TINT_FDI        0x8000E0   // .fdi
#define BROWSER_TINT_ZIP        0x00B0B0   // .zip

// ============================================================
// Цвета иконок кнопок управления плеером.
// ============================================================
#define CTRL_ICON_NAV           0x5070E0   // Prev/Next (синий)
#define CTRL_ICON_PLAY          0x00C860   // Play (зелёный)
#define CTRL_ICON_PAUSE         0xFFB820   // Pause (жёлто-оранжевый)
#define CTRL_ICON_STOP          0xFF3030   // Stop (красный)
#define CTRL_ICON_REC           0xFF3030   // Rec (красный)
#define CTRL_ICON_EJECT         0x808080   // Eject (серый)

// ============================================================
// Просмотрщики файлов (свои «миры»).
// ============================================================
// .scr — просмотр экранов Spectrum (чёрный фон, полосы-имитация ленты)
#define VIEWER_BG               0x000000   // фон экрана просмотрщика .scr
#define VIEWER_BORDER_BLUE      0x0000D8   // полоса «бордюра» (синяя)
#define VIEWER_BORDER_YELLOW    0xD8D800   // полоса «бордюра» (жёлтая)
// .txt — просмотр текста (белый фон, чёрный текст)
#define TXTVIEW_BG              0xFFFFFF   // фон текстового просмотрщика
#define TXTVIEW_TEXT            0x000000   // цвет текста в просмотрщике

// Инициализация темы (вызывается один раз при старте)
void theme_init(void);

#ifdef __cplusplus
}
#endif