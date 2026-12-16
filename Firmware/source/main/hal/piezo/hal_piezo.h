#pragma once

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t hal_piezo_init(void);
void hal_piezo_set_volume(uint8_t percent);
uint8_t hal_piezo_get_volume(void);

#ifdef __cplusplus
}
#endif