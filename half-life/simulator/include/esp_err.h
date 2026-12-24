#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
typedef int esp_err_t;
enum { ESP_FAIL = -1, ESP_OK = 0, ESP_ERR_NO_MEM = 0x101, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE,
       ESP_ERR_INVALID_SIZE, ESP_ERR_NOT_FOUND, ESP_ERR_NOT_SUPPORTED, ESP_ERR_TIMEOUT,
       ESP_ERR_NVS_NO_FREE_PAGES = 0x110d, ESP_ERR_NVS_NEW_VERSION_FOUND = 0x1110 };
#ifdef __cplusplus
extern "C"
#endif
const char *esp_err_to_name(esp_err_t error);
#define ESP_ERROR_CHECK(x) do { if ((x) != ESP_OK) abort(); } while (0)
