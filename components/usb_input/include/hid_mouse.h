/* Mouse reports from their HID report descriptor (report protocol): 8 to 16-bit motion, wheel and up to eight
   buttons, with or without report IDs. The boot protocol has no wheel and only 8-bit motion, which clips fast
   turns. Portable, so tests/test_hid_mouse.c runs it on the PC. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { HID_MOUSE_BUTTONS = 8 };

typedef struct {
    bool present, is_signed;
    uint8_t report_id;   /* 0 when the interface uses no report IDs */
    uint8_t size;        /* bits, 1..32 */
    uint16_t bit;        /* offset in the report data, after the ID byte */
} hid_mouse_field;

typedef struct {
    bool uses_ids;
    hid_mouse_field x, y, wheel, button[HID_MOUSE_BUTTONS];
} hid_mouse_layout;

typedef struct {
    int dx, dy, wheel;
    uint8_t buttons;     /* bit 0 left, 1 right, 2 middle, 3 and 4 side buttons */
} hid_mouse_state;

/* False if the descriptor has no mouse with relative X and Y, or is malformed. */
bool hid_mouse_parse(const uint8_t *descriptor, size_t length, hid_mouse_layout *layout);
/* Decodes one report. Motion is that of this report only; buttons keep their state when the report has none.
   False if the report carries no mouse field. */
bool hid_mouse_decode(const hid_mouse_layout *layout, const uint8_t *report, size_t length, hid_mouse_state *state);
