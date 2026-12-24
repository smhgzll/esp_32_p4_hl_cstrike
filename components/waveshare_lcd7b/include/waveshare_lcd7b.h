/* Waveshare ESP32-P4-WIFI6-Touch-LCD-7B: EK79007 1024x600 MIPI-DSI panel, backlight, GT911 multi-touch
   and the microSD supply switch. Pins and timings come from Waveshare's Apache-2.0 BSP 3.0.1 and were
   checked on a board (silicon v3.2) in the P4-DOS project. */
#pragma once

#include "esp_err.h"
#include "esp_lcd_types.h"
#include <stdbool.h>
#include <stdint.h>

enum { LCD7B_WIDTH = 1024, LCD7B_HEIGHT = 600, LCD7B_MAX_TOUCHES = 5 };

/* Panel with `frame_buffers` RGB565 frame buffers in PSRAM, all black. The backlight stays off. */
esp_err_t lcd7b_panel_init(int frame_buffers, esp_lcd_panel_handle_t *panel);
esp_err_t lcd7b_brightness(unsigned percent);

/* The card's supply goes through a P-FET on GPIO45 (low = on). Call before mounting. */
esp_err_t lcd7b_sd_power_on(void);

typedef struct {
    uint16_t x, y;   /* picture coordinates: 0,0 is the top left of what the player sees */
    uint8_t id;
} lcd7b_touch;

/* The picture is turned 180 degrees by the PPA (as Waveshare's own examples do), and the GT911 reports
   coordinates turned 180 degrees from the panel scan, so the two cancel. */
esp_err_t lcd7b_touch_init(void);
/* Returns the number of contacts, 0 when all fingers are up, -1 when there is no new report. */
int lcd7b_touch_read(lcd7b_touch points[LCD7B_MAX_TOUCHES]);
