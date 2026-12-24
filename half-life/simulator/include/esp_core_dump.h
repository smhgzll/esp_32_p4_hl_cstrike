#pragma once
#include "esp_err.h"
static inline esp_err_t esp_core_dump_image_get(size_t *address, size_t *size) { *address = *size = 0; return ESP_ERR_NOT_FOUND; }
static inline esp_err_t esp_core_dump_image_erase(void) { return ESP_OK; }
