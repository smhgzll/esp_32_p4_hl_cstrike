#pragma once
#include "esp_err.h"
typedef enum { ESP_LOG_NONE, ESP_LOG_ERROR, ESP_LOG_WARN, ESP_LOG_INFO } esp_log_level_t;
#ifdef __cplusplus
extern "C" {
#endif
void sim_log(char level, const char *tag, const char *format, ...);
#ifdef __cplusplus
}
#endif
#define ESP_LOGE(tag, ...) sim_log('E', tag, __VA_ARGS__)
#define ESP_LOGW(tag, ...) sim_log('W', tag, __VA_ARGS__)
#define ESP_LOGI(tag, ...) sim_log('I', tag, __VA_ARGS__)
#define ESP_LOGD(tag, ...) ((void)(tag))
static inline void esp_log_level_set(const char *tag, esp_log_level_t level) { (void)tag; (void)level; }
