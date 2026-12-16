#pragma once

#include "tape_source.h"

#ifdef __cplusplus
extern "C" {
#endif

// Получить бэкенд TZX (регистрируется в tape_source.c).
const tape_source_t* tzx_get_source(void);

#ifdef __cplusplus
}
#endif