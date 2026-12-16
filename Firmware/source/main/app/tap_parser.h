#pragma once

#include "tape_source.h"

#ifdef __cplusplus
extern "C" {
#endif

// Получить бэкенд TAP (регистрируется в tape_source.c).
const tape_source_t* tap_get_source(void);

#ifdef __cplusplus
}
#endif