#pragma once
#include "esp_heap_caps.h"
#ifdef __cplusplus
extern "C"
#endif
esp_err_t heap_caps_add_region_with_caps(const uint32_t caps[], intptr_t start, intptr_t end);
