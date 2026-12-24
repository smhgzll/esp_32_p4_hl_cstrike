#pragma once
#include "esp_err.h"
#define RTC_NOINIT_ATTR
typedef enum { ESP_RST_POWERON = 1, ESP_RST_PANIC = 4, ESP_RST_INT_WDT, ESP_RST_TASK_WDT } esp_reset_reason_t;
static inline esp_reset_reason_t esp_reset_reason(void) { return ESP_RST_POWERON; }
void esp_restart(void) __attribute__((noreturn));
