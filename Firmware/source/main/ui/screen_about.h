#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Экран About: splash-кадр → титры (прокрутка) → зацикливание.
// Кнопки: Back (правый низ, выход), LNG (левый низ, RU<->EN — заглушка).
void screen_about_show(void);

#ifdef __cplusplus
}
#endif
