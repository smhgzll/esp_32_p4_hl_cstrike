#pragma once
#include "esp_err.h"
typedef int nvs_handle_t;
enum { NVS_READONLY, NVS_READWRITE };
esp_err_t nvs_open(const char *space, int mode, nvs_handle_t *out);
esp_err_t nvs_get_str(nvs_handle_t store, const char *key, char *out, size_t *length);
esp_err_t nvs_set_str(nvs_handle_t store, const char *key, const char *value);
static inline esp_err_t nvs_commit(nvs_handle_t store) { (void)store; return ESP_OK; }
static inline void nvs_close(nvs_handle_t store) { (void)store; }
