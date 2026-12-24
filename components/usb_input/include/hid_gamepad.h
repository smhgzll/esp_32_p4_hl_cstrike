/*
 * Game controllers on USB HID (joysticks, gamepads, flight sticks): a report-descriptor parser that finds the
 * controller's axes, hat switch, D-pad and buttons, and a decoder for its input reports. Portable, so the host
 * tests run it on real controllers' descriptors; the USB driver (components/usb_hid) feeds it.
 *
 * Only the first joystick, gamepad or multi-axis application collection of an interface is used. Buttons must
 * be variable fields (one bit each, the usual layout); buttons reported as an array of usages are not decoded.
 */
#ifndef P4_HID_GAMEPAD_H
#define P4_HID_GAMEPAD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* axes, in the order of their Generic Desktop usages (X 30h ... Dial 37h); throttle and rudder (Simulation
 * Controls page) fill the slider and dial slots when those are free */
enum { HGP_X, HGP_Y, HGP_Z, HGP_RX, HGP_RY, HGP_RZ, HGP_SLIDER, HGP_DIAL, HGP_AXES };
#define HGP_MAX_BUTTONS 32
#define HGP_HAT_CENTER  (-1)

typedef struct {
    int16_t axis[HGP_AXES];   /* -32768 (left, up, forward) .. 32767; 0 for axes the controller lacks */
    int8_t hat;               /* 0 up, 1 up-right, 2 right ... 7 up-left; HGP_HAT_CENTER when released */
    uint32_t buttons;         /* bit n: button n+1 pressed */
} HidGamepadState;

typedef struct {
    uint8_t report_id;        /* 0 when the controller uses no report IDs */
    uint16_t bit;             /* offset in the report's data, after the ID byte */
    uint8_t size;             /* bits, 1..32 */
    int32_t min, max;         /* logical range */
} HidField;

typedef struct {
    uint16_t usage;           /* the application collection: 4 joystick, 5 gamepad, 8 multi-axis controller */
    bool uses_ids;
    uint8_t axes;             /* bit per HGP_* axis present */
    HidField axis[HGP_AXES];
    bool has_hat;
    HidField hat;
    uint8_t dpad;             /* bit per D-pad button present: 0 up, 1 down, 2 right, 3 left */
    HidField dpad_field[4];
    uint8_t nbuttons;         /* the highest button number present */
    uint32_t button_mask;     /* bit n: button n+1 is present */
    HidField button[HGP_MAX_BUTTONS];
} HidGamepadLayout;

/* finds a controller in a report descriptor; false if the descriptor has none (a keyboard, a mouse, ...) or is
 * malformed */
bool hid_gamepad_parse(const uint8_t *desc, size_t len, HidGamepadLayout *out);
/* centred and released */
void hid_gamepad_reset(HidGamepadState *st);
/* updates st with the fields one input report carries (the report as received: with its ID byte if the
 * controller uses report IDs); false if the report carries none of them */
bool hid_gamepad_decode(const HidGamepadLayout *l, const uint8_t *report, size_t len, HidGamepadState *st);
/* "X Y Z Rz hat 12 buttons" for listings */
void hid_gamepad_describe(const HidGamepadLayout *l, char *buf, size_t n);

#ifdef __cplusplus
}
#endif

#endif /* P4_HID_GAMEPAD_H */
