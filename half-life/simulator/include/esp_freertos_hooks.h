#pragma once
#include "esp_err.h"
static inline esp_err_t esp_register_freertos_tick_hook_for_cpu(void (*hook)(void), unsigned core) { (void)hook; (void)core; return ESP_FAIL; }
