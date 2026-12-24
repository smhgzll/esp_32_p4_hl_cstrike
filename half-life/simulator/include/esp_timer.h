#pragma once
#include <stdint.h>
int64_t esp_timer_get_time(void);

// No timers: the one in the firmware only forgets old crashes.
typedef struct esp_timer *esp_timer_handle_t;
typedef struct { void (*callback)(void *); void *arg; const char *name; } esp_timer_create_args_t;
static inline int esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *out) { return -1; }
static inline int esp_timer_start_once(esp_timer_handle_t timer, uint64_t us) { return -1; }
