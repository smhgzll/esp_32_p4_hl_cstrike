#pragma once
#include "esp_err.h"
typedef struct { uint32_t address, size; } esp_partition_t;
typedef uint32_t esp_partition_mmap_handle_t;
enum { ESP_PARTITION_TYPE_DATA = 1, ESP_PARTITION_SUBTYPE_DATA_COREDUMP = 3, ESP_PARTITION_MMAP_DATA = 0 };
const esp_partition_t *esp_partition_find_first(int type, int subtype, const char *label);
esp_err_t esp_partition_mmap(const esp_partition_t *part, size_t offset, size_t size, int memory, const void **out,
                             esp_partition_mmap_handle_t *handle);
static inline void esp_partition_munmap(esp_partition_mmap_handle_t handle) { (void)handle; }
static inline esp_err_t esp_partition_read(const esp_partition_t *part, size_t offset, void *out, size_t size)
{ (void)part; (void)offset; (void)out; (void)size; return ESP_FAIL; }
