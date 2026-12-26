#pragma once
#include "esp_err.h"
#include <stdint.h>

#ifndef LAKESHARK_RENDER_WIDTH
#define LAKESHARK_RENDER_WIDTH 400
#define LAKESHARK_RENDER_HEIGHT 240
#endif
#ifdef LAKESHARK_XASH_LCD7B
/* The size can change while running. LAKESHARK_RENDER_* is the one to start with. */
extern int game_width, game_height;
#define GAME_WIDTH game_width
#define GAME_HEIGHT game_height
/* Between two frames, from the task that draws them. On ESP_ERR_NO_MEM the old size stays. */
esp_err_t game_display_set_size(int width, int height);
#else
enum { GAME_WIDTH = LAKESHARK_RENDER_WIDTH, GAME_HEIGHT = LAKESHARK_RENDER_HEIGHT };
#endif

esp_err_t game_display_init(void);
esp_err_t game_display_brightness(unsigned percent);
esp_err_t game_display_blank_for_restart(void);
/* Get the next writable frame. Its ownership passes to the presenter on submit. */
uint16_t *game_display_buffer(void);
#ifdef LAKESHARK_XASH_LCD7B
/* Takes a finished frame of the same size and kind (heap_caps_free) instead of that one, and returns that one. */
uint16_t *game_display_exchange(uint16_t *frame);
#endif
esp_err_t game_display_present(void);
/* Wait for the last submitted buffer to complete a full LCD refresh. */
esp_err_t game_display_wait_visible(void);
unsigned game_display_scale_us(void);
/* LCD-7B: the part of the panel the picture covers, to place touches in it. */
void game_display_view(int *x, int *y, int *width, int *height);
