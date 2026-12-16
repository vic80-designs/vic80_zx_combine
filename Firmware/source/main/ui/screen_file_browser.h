#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BROWSER_CTX_TAPE = 0,
    BROWSER_CTX_DISK,
    BROWSER_CTX_VIEWER,
    BROWSER_CTX_SYSTEM
} browser_context_t;

// Показать файловый браузер (с контекстом)
void screen_file_browser_show(browser_context_t ctx);

#ifdef __cplusplus
}
#endif