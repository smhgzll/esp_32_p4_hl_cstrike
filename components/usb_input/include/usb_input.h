/* USB keyboards, mice and game controllers on the board's USB-A port, for one consumer (the game thread).
   Keys, buttons and wheel steps arrive in order through a queue; motion is accumulated, so none of it is lost
   however slow a frame is. */
#pragma once
#include "esp_err.h"
#include "hid_gamepad.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum { USB_INPUT_KEY, USB_INPUT_BUTTON, USB_INPUT_WHEEL } usb_input_type;
typedef struct {
    uint8_t type;
    uint8_t code;    /* KEY: HID keyboard usage, 0xE0-0xE7 for modifiers. BUTTON: 0 left, 1 right, 2 middle, ... */
    int8_t value;    /* KEY, BUTTON: 1 down, 0 up. WHEEL: steps, positive away from the player */
    uint8_t mods;    /* KEY: modifier byte of the same report (bit 1 and 5 Shift, bit 6 AltGr) */
} usb_input_event;

esp_err_t usb_input_start(int core);
bool usb_input_next(usb_input_event *event);
/* True once after events were dropped (nobody read the queue for a long time, as during a map load): the
   consumer must release everything it believes is held. */
bool usb_input_overflowed(void);
void usb_input_motion(int *dx, int *dy);
/* False without a controller. */
bool usb_input_gamepad(HidGamepadState *state, uint8_t *axes);
void usb_input_counts(int *keyboards, int *mice, int *gamepads);
