#pragma once
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef LAKESHARK_XASH_LCD7B
#define XASH_ASSET_ROOT "/sdcard"
#define XASH_SAVE_ROOT XASH_ASSET_ROOT "/saves"
#else
#define XASH_ASSET_ROOT "/xash"
#define XASH_SAVE_ROOT XASH_ASSET_ROOT "/lakeshark-half-life"
#endif

extern const char *xash_save_root;

void xash_input_init(void);
void xash_input_frame(void);
unsigned xash_brightness(void);
void xash_draw_controls(uint16_t *pixels);
void xash_capture_frame(void);
void xash_hold_scanout(void);
bool xash_use_retail_menu(void);
void xash_release_retail_menu(void);
void xash_register_launch_commands(void);
void xash_return_to_title(void);
void xash_splash(void);
void xash_recover_fatal(void);
void xash_quit_to_library(void);
bool xash_audio_muted(void);
void xash_set_audio_muted(bool muted);
void xash_mute_session(void);
int xash_audio_take_peak(void);
unsigned xash_audio_volume(void);
esp_err_t xash_apply_audio_volume(unsigned volume);

// Engine heap allocations. A failed allocation on the game thread evicts idle
// cached sounds and retries once before the engine reports out of memory.
void xash_mark_game_thread(void);
void xash_small_blocks_init(void);  // small_blocks.c, LCD-7B
void *xash_engine_malloc(size_t size);
void *xash_engine_realloc(void *memory, size_t size);
void xash_make_room(size_t size);  // the same for one PSRAM block, allocating nothing

// Studio models and sprites that are read when they are first used (model_cache_esp32.c).
bool xash_model_cache_drop(bool idle_only);        // one item, the least recently used; false: none to drop
void xash_model_cache_keep_free(size_t bytes);     // room for allocations outside the engine
void xash_model_cache_stats(unsigned *items, unsigned *loads);
void xash_model_cache_frame(void);                 // once per frame, between two pictures

bool xash_statlog_on(void);  // p4_statlog, input_lcd7b.c

#ifdef LAKESHARK_XASH_DIAGNOSTICS
void lakeshark_native_benchmark(void);
#endif
