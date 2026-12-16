#include "screen_about.h"
#include "screen_settings.h"
#include "ui_widgets.h"
#include "build_config.h"
#include "tape_player.h"
#include "ui.h"
#include "theme.h"
#include "version.h"

#include "lvgl.h"
#include "esp_log.h"

LV_FONT_DECLARE(font_cyr_14)

static const char *TAG = "about";

// ============================================================
// Текст титров (RU — основной). Каждая строка массива —
// "H" = заголовок секции (синий), "T" = обычный текст.
// Пустая строка = вертикальный пробел.
// ============================================================
typedef struct { char kind; const char *text; } about_line_t;

static const about_line_t k_titres_ru[] = {
    { 'H', "ZX COMBINE" },
    { 'T', "by vic80" },
    { 'T', "v1.0.0" },
    { 'T', "" },
    { 'T', "Разработано в 2026 году" },
    { 'T', "специально для любителей" },
    { 'T', "ретро-железа и оригинальных" },
    { 'T', "компьютеров ZX Spectrum." },
    { 'T', "" },

    { 'H', "Главная благодарность" },
    { 'T', "Особая, самая искренняя" },
    { 'T', "благодарность моей любимой жене" },
    { 'T', "за её ангельское терпение." },
    { 'T', "За то, что в наше общее" },
    { 'T', "свободное время она неделями" },
    { 'T', "наблюдала лишь спину мужа," },
    { 'T', "склонившегося над клавиатурой и" },
    { 'T', "паяльником, но ни словом, ни" },
    { 'T', "делом не показала недовольства," },
    { 'T', "а бережно поддерживала меня" },
    { 'T', "в моём хобби." },
    { 'T', "Без твоего тепла этого устройства" },
    { 'T', "бы не существовало!" },
    { 'T', "" },

    { 'H', "О концепции и универсальности" },
    { 'T', "Изначально девайс создавался" },
    { 'T', "как личный проект \"под себя\" -" },
    { 'T', "для оживления восстановленного" },
    { 'T', "из пепла \"Пентагона-128\"." },
    { 'T', "Однако вся архитектура" },
    { 'T', "устройства изначально" },
    { 'T', "спроектирована абсолютно" },
    { 'T', "универсальной и" },
    { 'T', "мультиплатформенной:" },
    { 'T', "- Как магнитофонный движок" },
    { 'T', "  (Universal Tape Engine) полностью" },
    { 'T', "  изолирован от логики конкретного" },
    { 'T', "  ПК, так и будущий модуль" },
    { 'T', "  эмуляции дисковода закладывается" },
    { 'T', "  независимым от конкретной" },
    { 'T', "  архитектуры. Это позволит в" },
    { 'T', "  будущем легко адаптировать весь" },
    { 'T', "  комбайн под любую другую" },
    { 'T', "  восьмибитную систему (БК-0010," },
    { 'T', "  MSX, Amstrad CPC, Atari и др.)." },
    { 'T', "" },

    { 'H', "Условия использования," },
    { 'H', "Open Source и Форки" },
    { 'T', "Проект является полностью" },
    { 'T', "открытым (Open Source) и" },
    { 'T', "распространяется под лицензией" },
    { 'T', "CC BY-NC-SA. Исходный код и схемы" },
    { 'T', "предоставляются исключительно для" },
    { 'T', "ЛИЧНОГО, НЕКОММЕРЧЕСКОГО" },
    { 'T', "использования (DIY) по принципу" },
    { 'T', "\"As Is\" (Как есть)." },
    { 'T', "Любые модификации, форки и" },
    { 'T', "доработки (включая создание" },
    { 'T', "парсеров под другие" },
    { 'T', "ретро-компьютеры) обязаны" },
    { 'T', "оставаться открытыми и содержать" },
    { 'T', "явное указание, что они основаны" },
    { 'T', "на оригинальном проекте ZX Combine" },
    { 'T', "от vic80. Коммерческое" },
    { 'T', "производство плат или готовых" },
    { 'T', "устройств на продажу без личного" },
    { 'T', "согласия автора - строго" },
    { 'T', "запрещено. Пожалуйста, уважайте" },
    { 'T', "чужой труд - сохраняйте и" },
    { 'T', "обязательно указывайте авторство." },
    { 'T', "" },

    { 'H', "Дорожная карта развития" },
    { 'T', "- v1.0.0 (Текущая): Графический" },
    { 'T', "  плеер TAP/TZX" },
    { 'T', "- v1.1.0: Эмуляция магнитофона +" },
    { 'T', "  запись (RMT RX)" },
    { 'T', "- v1.2.0: Эмуляция дисковода" },
    { 'T', "  (34-pin FDD шлейф, Gotek-style)" },
    { 'T', "- v1.3.0: Дисковод + запись" },
    { 'T', "  образов дискет" },
    { 'T', "" },

    { 'H', "Техническая благодарность" },
    { 'T', "- Создателям проектов TZXDuino," },
    { 'T', "  MAXDuino и Gotek за колоссальное" },
    { 'T', "  вдохновение и вклад в" },
    { 'T', "  ретро-сообщество;" },
    { 'T', "- Разработчикам фреймворка ESP-IDF," },
    { 'T', "  операционной системы FreeRTOS" },
    { 'T', "  и графического движка LVGL v9.6;" },
    { 'T', "- Нейросети DeepSeek за неутомимую" },
    { 'T', "  работу в должности" },
    { 'T', "  Senior-инженера под моим чутким" },
    { 'T', "  руководством. Без ИИ этот софт" },
    { 'T', "  писался бы годами!" },
    { 'T', "" },

    { 'H', "Правовая оговорка" },
    { 'T', "Автор не несёт никакой" },
    { 'T', "ответственности за возможные сбои," },
    { 'T', "порчу оригинального" },
    { 'T', "ретро-железа или потерю данных -" },
    { 'T', "вы используете устройство на свой" },
    { 'T', "собственный страх и риск." },
    { 'T', "" },

    { 'H', "Всем успешных загрузок" },
    { 'H', "и лампового звука!" },
    { 'T', "" },
    { 'H', "И да минует вас" },
    { 'H', "R Tape loading error, 0:1 ;)" },
};

#define TITRES_COUNT (sizeof(k_titres_ru) / sizeof(k_titres_ru[0]))

// ============================================================
// Титры (EN — второй язык)
// ============================================================
static const about_line_t k_titres_en[] = {
    { 'H', "ZX COMBINE" },
    { 'T', "by vic80" },
    { 'T', "v1.0.0" },
    { 'T', "" },
    { 'T', "Developed in 2026 specifically" },
    { 'T', "for enthusiasts of vintage" },
    { 'T', "hardware and original ZX" },
    { 'T', "Spectrum computers." },
    { 'T', "" },

    { 'H', "Special Thanks" },
    { 'T', "Special and most sincere thanks" },
    { 'T', "to my beloved wife for her" },
    { 'T', "angelic patience. Throughout our" },
    { 'T', "shared free time, she spent" },
    { 'T', "weeks looking only at the back" },
    { 'T', "of her husband, who was bent" },
    { 'T', "over the keyboard and soldering" },
    { 'T', "iron. Yet, neither by word nor" },
    { 'T', "by deed did she show any" },
    { 'T', "displeasure, but tenderly" },
    { 'T', "supported me in my hobby." },
    { 'T', "Without your warmth, this" },
    { 'T', "device would not exist!" },
    { 'T', "" },

    { 'H', "Concept & Versatility" },
    { 'T', "Initially, this device was" },
    { 'T', "created as a personal \"for" },
    { 'T', "myself\" project to revive a" },
    { 'T', "Pentagon-128 restored from the" },
    { 'T', "ashes. However, the entire" },
    { 'T', "architecture of the device was" },
    { 'T', "designed from the ground up to" },
    { 'T', "be completely universal and" },
    { 'T', "multiplatform:" },
    { 'T', "- Just as the tape engine" },
    { 'T', "  (Universal Tape Engine) is" },
    { 'T', "  fully isolated from the logic" },
    { 'T', "  of a specific PC, the future" },
    { 'T', "  floppy drive emulation module" },
    { 'T', "  is also designed to be" },
    { 'T', "  architecture-independent." },
    { 'T', "This will allow the entire" },
    { 'T', "combine to be easily adapted in" },
    { 'T', "the future for any other 8-bit" },
    { 'T', "system (BK-0010, MSX, Amstrad" },
    { 'T', "CPC, Atari, etc.)." },
    { 'T', "" },

    { 'H', "Terms of Use," },
    { 'H', "Open Source & Forks" },
    { 'T', "The project is fully Open Source" },
    { 'T', "and is distributed under the" },
    { 'T', "CC BY-NC-SA license. The source" },
    { 'T', "code and schematics are provided" },
    { 'T', "solely for PERSONAL," },
    { 'T', "NON-COMMERCIAL use (DIY) on an" },
    { 'T', "\"As Is\" basis." },
    { 'T', "Any modifications, forks, and" },
    { 'T', "improvements (including creating" },
    { 'T', "tape/disk parsers for other" },
    { 'T', "retrocomputers) must remain open" },
    { 'T', "source and contain a clear" },
    { 'T', "statement that they are based on" },
    { 'T', "the original ZX Combine project" },
    { 'T', "by vic80. Commercial production" },
    { 'T', "of PCBs or complete devices for" },
    { 'T', "sale without the personal consent" },
    { 'T', "of the author is strictly" },
    { 'T', "prohibited. Please respect" },
    { 'T', "someone else's work - preserve" },
    { 'T', "and always state the authorship." },
    { 'T', "" },

    { 'H', "Development Roadmap" },
    { 'T', "- v1.0.0 (Current): Graphical" },
    { 'T', "  TAP/TZX Player" },
    { 'T', "- v1.1.0: Tape Emulation +" },
    { 'T', "  Recording (RMT RX)" },
    { 'T', "- v1.2.0: Floppy Drive Emulation" },
    { 'T', "  (34-pin FDD ribbon cable," },
    { 'T', "  Gotek-style)" },
    { 'T', "- v1.3.0: Floppy Drive + Disk" },
    { 'T', "  Image Recording" },
    { 'T', "" },

    { 'H', "Technical Acknowledgments" },
    { 'T', "- To the creators of TZXDuino," },
    { 'T', "  MAXDuino, and Gotek projects" },
    { 'T', "  for tremendous inspiration and" },
    { 'T', "  contribution to the" },
    { 'T', "  retro-community;" },
    { 'T', "- To the developers of the" },
    { 'T', "  ESP-IDF framework, FreeRTOS" },
    { 'T', "  operating system, and LVGL v9.6" },
    { 'T', "  graphics engine;" },
    { 'T', "- To the DeepSeek AI for" },
    { 'T', "  tireless work as a Senior" },
    { 'T', "  Engineer under my close" },
    { 'T', "  guidance. Without AI, this" },
    { 'T', "  software would have taken" },
    { 'T', "  years to write!" },
    { 'T', "" },

    { 'H', "Legal Disclaimer" },
    { 'T', "The author bears no" },
    { 'T', "responsibility for any potential" },
    { 'T', "malfunctions, damage to original" },
    { 'T', "retro-hardware, or data loss -" },
    { 'T', "you use the device completely" },
    { 'T', "at your own risk." },
    { 'T', "" },

    { 'H', "Happy loading and long live" },
    { 'H', "the retro sound!" },
    { 'T', "" },
    { 'H', "May you never hold the" },
    { 'H', "R Tape loading error, 0:1 ;)" },
};

#define TITRES_EN_COUNT (sizeof(k_titres_en) / sizeof(k_titres_en[0]))

// ============================================================
// Состояние
// ============================================================
static lv_obj_t     *s_scr        = NULL;
static lv_obj_t     *s_splash_grp = NULL; // группа splash-кадра
static lv_obj_t     *s_titres_cont = NULL; // контейнер титров (двигаем по Y)
static lv_obj_t     *s_bar        = NULL; // нижняя полоса (LNG/Back)
static lv_timer_t   *s_timer      = NULL; // общий таймер фаз
static int           s_titres_h   = 0;    // высота контейнера титров
static int           s_lang       = 0;    // 0 = RU, 1 = EN

#define SPLASH_MS        3500  // длительность splash-кадра
#define TITRES_PAUSE_MS  1800  // пауза на конце титров
#define TITRES_SPEED_PX_S 12   // скорость прокрутки (px/сек)
#define SCREEN_H         240   // высота экрана
#define BAR_H            30    // высота нижней полосы

// ------------------------------------------------------------
// Хелперы (strip/nav/lng) вынесены в ui_widgets (№2). Здесь только fade-in.
// ------------------------------------------------------------

// ------------------------------------------------------------
// Fade-in (как в splash)
// ------------------------------------------------------------
static void fade_in_cb(void *var, int32_t value) {
    lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)value, 0);
}
static void start_fade_in(lv_obj_t *obj, uint32_t duration, uint32_t delay) {
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_exec_cb(&a, fade_in_cb);
    lv_anim_set_values(&a, 0, LV_OPA_COVER);
    lv_anim_set_duration(&a, duration);
    lv_anim_set_delay(&a, delay);
    lv_anim_start(&a);
}

// ------------------------------------------------------------
// Прокрутка титров: анимация Y контейнера
// ------------------------------------------------------------
static void titres_y_cb(void *var, int32_t value) {
    lv_obj_set_y((lv_obj_t *)var, value);
}

// По завершении прокрутки: пауза -> снова splash (зацикливание)
static void on_titres_end(lv_anim_t *a);
static void titres_pause_done(lv_timer_t *t);
static void splash_done_cb(lv_timer_t *t);

static void show_splash(void);
static void show_titres(void);

static void start_titres_scroll(void) {
    if (!s_titres_cont) return;
    int view_h = SCREEN_H - BAR_H; // область над нижней полосой
    lv_obj_set_y(s_titres_cont, view_h); // старт под областью

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_titres_cont);
    lv_anim_set_exec_cb(&a, titres_y_cb);
    lv_anim_set_values(&a, view_h, -s_titres_h);
    uint32_t dist = (uint32_t)view_h + (uint32_t)s_titres_h;
    uint32_t dur = (dist * 1000) / TITRES_SPEED_PX_S;
    lv_anim_set_duration(&a, dur);
    lv_anim_set_path_cb(&a, lv_anim_path_linear);
    lv_anim_set_completed_cb(&a, on_titres_end);
    lv_anim_start(&a);
}

// ------------------------------------------------------------
// Фазы
// ------------------------------------------------------------
static void show_titres(void) {
    if (s_splash_grp) lv_obj_add_flag(s_splash_grp, LV_OBJ_FLAG_HIDDEN);
    if (s_bar) lv_obj_remove_flag(s_bar, LV_OBJ_FLAG_HIDDEN);   // кнопки — с титров
    if (s_titres_cont) {
        lv_obj_remove_flag(s_titres_cont, LV_OBJ_FLAG_HIDDEN);
        start_titres_scroll();
    }
}

static void on_titres_end(lv_anim_t *a) {
    (void)a;
    // пауза на конце, затем снова splash (через общий s_timer — чистится при выходе)
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    s_timer = lv_timer_create(titres_pause_done, TITRES_PAUSE_MS, NULL);
    lv_timer_set_repeat_count(s_timer, 1);
}

static void titres_pause_done(lv_timer_t *t) {
    (void)t;
    s_timer = NULL;
    if (s_titres_cont) lv_obj_add_flag(s_titres_cont, LV_OBJ_FLAG_HIDDEN);
    show_splash();
}

// Splash отыграл -> переход к титрам
static void splash_done_cb(lv_timer_t *t) {
    (void)t;
    s_timer = NULL;
    show_titres();
}

static void show_splash(void) {
    if (s_titres_cont) lv_obj_add_flag(s_titres_cont, LV_OBJ_FLAG_HIDDEN);
    if (s_bar) lv_obj_add_flag(s_bar, LV_OBJ_FLAG_HIDDEN);      // на заставке кнопок нет
    if (s_splash_grp) {
        lv_obj_remove_flag(s_splash_grp, LV_OBJ_FLAG_HIDDEN);
        // перезапуск fade-in всех детей (каскад)
        uint32_t n = lv_obj_get_child_count(s_splash_grp);
        for (uint32_t i = 0; i < n; i++) {
            lv_obj_t *ch = lv_obj_get_child(s_splash_grp, i);
            lv_obj_set_style_opa(ch, LV_OPA_TRANSP, 0);
            start_fade_in(ch, 600, i * 400);
        }
    }
    // Splash держим SPLASH_MS, затем — титры
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    s_timer = lv_timer_create(splash_done_cb, SPLASH_MS, NULL);
    lv_timer_set_repeat_count(s_timer, 1);
}

// ------------------------------------------------------------
// Построение титров для указанного языка (RU=0, EN=1)
// ------------------------------------------------------------
static void build_titres(int lang) {
    if (!s_titres_cont) return;
    lv_obj_clean(s_titres_cont);

    if (lang == 0) {
        for (size_t i = 0; i < TITRES_COUNT; i++) {
            const about_line_t *ln = &k_titres_ru[i];
            lv_obj_t *lbl = lv_label_create(s_titres_cont);
            lv_label_set_text(lbl, (ln->text[0] == '\0') ? " " : ln->text);
            lv_obj_set_style_text_font(lbl, &font_cyr_14, 0);
            lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_style_text_color(lbl,
                lv_color_hex(ln->kind == 'H' ? THEME_COLOR_PATH : THEME_COLOR_TEXT), 0);
        }
    } else {
        for (size_t i = 0; i < TITRES_EN_COUNT; i++) {
            const about_line_t *ln = &k_titres_en[i];
            lv_obj_t *lbl = lv_label_create(s_titres_cont);
            lv_label_set_text(lbl, (ln->text[0] == '\0') ? " " : ln->text);
            lv_obj_set_style_text_font(lbl, &font_cyr_14, 0);
            lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_style_text_color(lbl,
                lv_color_hex(ln->kind == 'H' ? THEME_COLOR_PATH : THEME_COLOR_TEXT), 0);
        }
    }
    lv_obj_update_layout(s_titres_cont);
    s_titres_h = lv_obj_get_height(s_titres_cont);
    (void)TITRES_EN_COUNT;
}

// ------------------------------------------------------------
// Кнопки
// ------------------------------------------------------------
static void on_back(lv_event_t *e) {
    (void)e;
    tape_player_play_click();
    // ⚠️ стоп анимации титров перед удалением экрана (грабля lv_anim)
    if (s_titres_cont) lv_anim_delete(s_titres_cont, titres_y_cb);
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    lv_anim_delete(NULL, fade_in_cb);
    screen_settings_show();
}

static void on_lng(lv_event_t *e) {
    (void)e;
    tape_player_play_click();
    // Переключение языка без splash: перестроить титры и перезапустить прокрутку
    s_lang = (s_lang == 0) ? 1 : 0;
    if (s_titres_cont) lv_anim_delete(s_titres_cont, titres_y_cb);
    build_titres(s_lang);
    start_titres_scroll(); // с текущего состояния — по новой
}


// ------------------------------------------------------------
// Построение экрана
// ------------------------------------------------------------
void screen_about_show(void) {
    s_scr = lv_obj_create(NULL);
    lv_screen_load_anim(s_scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);
    lv_obj_set_style_bg_color(s_scr, lv_color_hex(THEME_COLOR_BG), 0);

    // ---- Нижняя полоса с кнопками (видна только на титрах; скрыта изначально) ----
    s_bar = lv_obj_create(s_scr);
    lv_obj_set_size(s_bar, 320, BAR_H);
    lv_obj_align(s_bar, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(s_bar, lv_color_hex(THEME_COLOR_STATUSBAR), 0);
    lv_obj_set_style_bg_opa(s_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_bar, 0, 0);
    lv_obj_set_style_radius(s_bar, 0, 0);
    lv_obj_set_style_pad_all(s_bar, 2, 0);
    lv_obj_set_scrollbar_mode(s_bar, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(s_bar, LV_OBJ_FLAG_SCROLLABLE);
    ui_nav_button_left(s_bar, "EN/RU", on_lng);
    ui_back_button(s_bar, on_back);

    // ---- Splash-группа (кадр как на загрузке) ----
    s_splash_grp = lv_obj_create(s_scr);
    lv_obj_set_size(s_splash_grp, 320, SCREEN_H);       // на весь экран
    lv_obj_align(s_splash_grp, LV_ALIGN_TOP_MID, 0, 0);
    ui_strip_style(s_splash_grp);
    lv_obj_set_style_pad_all(s_splash_grp, 0, 0);
    lv_obj_set_scrollbar_mode(s_splash_grp, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(s_splash_grp, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(s_splash_grp, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *t1 = lv_label_create(s_splash_grp);
    lv_label_set_text(t1, "ZX Combine");
    lv_obj_set_style_text_font(t1, &lv_font_montserrat_40, 0);
    lv_obj_set_style_text_color(t1, lv_color_hex(THEME_COLOR_PATH), 0);
    lv_obj_align(t1, LV_ALIGN_CENTER, 0, -45);

    lv_obj_t *t2 = lv_label_create(s_splash_grp);
    lv_label_set_text(t2, ZX_EDITION_LABEL);
    lv_obj_set_style_text_font(t2, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(t2, lv_color_hex(THEME_COLOR_BAR_TEXT), 0);
    lv_obj_align(t2, LV_ALIGN_CENTER, 0, -5);

    lv_obj_t *t3 = lv_label_create(s_splash_grp);
    lv_label_set_text(t3, "by vic80");
    lv_obj_set_style_text_font(t3, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(t3, lv_color_hex(THEME_COLOR_PATH), 0);
    lv_obj_align(t3, LV_ALIGN_CENTER, 0, 30);

    lv_obj_t *t4 = lv_label_create(s_splash_grp);
    lv_label_set_text(t4, ZX_COMBINE_VERSION);
    lv_obj_set_style_text_color(t4, lv_color_hex(THEME_COLOR_MUTED), 0);
    lv_obj_align(t4, LV_ALIGN_BOTTOM_MID, 0, -5);

    // ---- Окно титров (viewport: обрезает текст над полосой) ----
    lv_obj_t *titres_view = lv_obj_create(s_scr);
    lv_obj_set_size(titres_view, 320, SCREEN_H - BAR_H);   // область над полосой
    lv_obj_align(titres_view, LV_ALIGN_TOP_MID, 0, 0);
    ui_strip_style(titres_view);
    lv_obj_set_style_pad_all(titres_view, 0, 0);
    lv_obj_set_scrollbar_mode(titres_view, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(titres_view, LV_OBJ_FLAG_SCROLLABLE); // стилус не скроллит
    lv_obj_clear_flag(titres_view, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(titres_view, LV_OBJ_FLAG_OVERFLOW_VISIBLE); // обрезать содержимое

    // ---- Контейнер титров (двигаем по Y внутри окна) ----
    s_titres_cont = lv_obj_create(titres_view);
    lv_obj_set_width(s_titres_cont, 320);
    lv_obj_set_height(s_titres_cont, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(s_titres_cont, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_titres_cont, 0, 0);
    lv_obj_set_style_pad_all(s_titres_cont, 0, 0);
    lv_obj_set_style_pad_row(s_titres_cont, 2, 0);
    lv_obj_set_flex_flow(s_titres_cont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_titres_cont, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollbar_mode(s_titres_cont, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(s_titres_cont, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(s_titres_cont, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(s_titres_cont, LV_ALIGN_TOP_MID, 0, 0);

    // Титры строим функцией (язык s_lang)
    build_titres(s_lang);

    // ---- Старт: splash-фаза ----
    show_splash();

    ESP_LOGI(TAG, "About screen shown (titres h=%d)", s_titres_h);
}


