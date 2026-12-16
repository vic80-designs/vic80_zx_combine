#include "lv_port_indev.h"
#include "hal_touch.h"

#include "lvgl.h"
#include "esp_log.h"

static const char *TAG = "lv_port_indev";

// ------------------------------------------------------------
// Callback: LVGL просит координаты тача
// ------------------------------------------------------------
static void touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data) {
    uint16_t x = 0, y = 0;

    if (hal_touch_read_pixels(&x, &y)) {
        data->point.x = x;
        data->point.y = y;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

// ------------------------------------------------------------
// Инициализация тача для LVGL
// ------------------------------------------------------------
void lv_port_indev_init(void) {
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, touch_read_cb);

    ESP_LOGI(TAG, "LVGL input device initialized (touch)");
}