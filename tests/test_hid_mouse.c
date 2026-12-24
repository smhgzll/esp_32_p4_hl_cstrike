/* cc -Wall -Wextra -fsanitize=address,undefined -Icomponents/usb_input/include tests/test_hid_mouse.c
      components/usb_input/hid_mouse.c -o /tmp/t && /tmp/t */
#include "hid_mouse.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

/* HID 1.11 appendix E.10: three-button boot mouse */
static const uint8_t boot_mouse[] = {
    0x05,1,0x09,2,0xa1,1,0x09,1,0xa1,0,0x05,9,0x19,1,0x29,3,0x15,0,0x25,1,0x95,3,0x75,1,0x81,2,0x95,1,0x75,5,0x81,1,
    0x05,1,0x09,0x30,0x09,0x31,0x15,0x81,0x25,0x7f,0x75,8,0x95,2,0x81,6,0xc0,0xc0 };
/* gaming receiver style: report ID 2, 16 buttons, packed 12-bit X/Y, wheel, then a consumer collection with ID 3 */
static const uint8_t gaming_mouse[] = {
    0x05,1,0x09,2,0xa1,1,0x85,2,0x09,1,0xa1,0,0x05,9,0x19,1,0x29,0x10,0x15,0,0x25,1,0x95,0x10,0x75,1,0x81,2,
    0x05,1,0x16,0x01,0xf8,0x26,0xff,0x07,0x75,0x0c,0x95,2,0x09,0x30,0x09,0x31,0x81,6,
    0x15,0x81,0x25,0x7f,0x75,8,0x95,1,0x09,0x38,0x81,6,0xc0,0xc0,
    0x05,0x0c,0x09,1,0xa1,1,0x85,3,0x75,0x10,0x95,2,0x15,1,0x26,0xff,2,0x19,1,0x2a,0xff,2,0x81,0,0xc0 };
/* 16-bit motion, no IDs */
static const uint8_t wide_mouse[] = {
    0x05,1,0x09,2,0xa1,1,0x09,1,0xa1,0,0x05,9,0x19,1,0x29,5,0x15,0,0x25,1,0x75,1,0x95,5,0x81,2,0x75,3,0x95,1,0x81,3,
    0x05,1,0x09,0x30,0x09,0x31,0x16,0x01,0x80,0x26,0xff,0x7f,0x75,0x10,0x95,2,0x81,6,
    0x09,0x38,0x15,0x81,0x25,0x7f,0x75,8,0x95,1,0x81,6,0xc0,0xc0 };
static const uint8_t keyboard[] = {
    0x05,1,0x09,6,0xa1,1,0x05,7,0x19,0xe0,0x29,0xe7,0x15,0,0x25,1,0x75,1,0x95,8,0x81,2,0x95,1,0x75,8,0x81,1,
    0x95,6,0x75,8,0x15,0,0x25,0x65,0x05,7,0x19,0,0x29,0x65,0x81,0,0xc0 };
/* absolute pointer (tablet): X and Y exist but are not relative */
static const uint8_t tablet[] = {
    0x05,1,0x09,2,0xa1,1,0x09,1,0xa1,0,0x09,0x30,0x09,0x31,0x15,0,0x26,0xff,0x7f,0x75,0x10,0x95,2,0x81,2,0xc0,0xc0 };

int main(void)
{
    hid_mouse_layout l;
    hid_mouse_state s = {0};

    CHECK(hid_mouse_parse(boot_mouse, sizeof(boot_mouse), &l) && !l.uses_ids && !l.wheel.present);
    CHECK(hid_mouse_decode(&l, (const uint8_t[]){0x05, 0xfe, 0x03}, 3, &s));
    CHECK(s.dx == -2 && s.dy == 3 && s.buttons == 5 && s.wheel == 0);

    memset(&s, 0, sizeof(s));
    CHECK(hid_mouse_parse(gaming_mouse, sizeof(gaming_mouse), &l) && l.uses_ids && l.wheel.present);
    /* x = -300 (0xed4), y = 1000 (0x3e8), wheel -1, buttons 1 and 4 */
    CHECK(hid_mouse_decode(&l, (const uint8_t[]){2, 0x09, 0, 0xd4, 0x8e, 0x3e, 0xff}, 7, &s));
    CHECK(s.dx == -300 && s.dy == 1000 && s.wheel == -1 && s.buttons == 9);
    /* another report ID leaves motion at zero and the buttons as they were */
    CHECK(!hid_mouse_decode(&l, (const uint8_t[]){3, 0xe9, 0, 0, 0}, 5, &s));
    CHECK(s.dx == 0 && s.dy == 0 && s.buttons == 9);
    /* a truncated report must not read past its end */
    CHECK(hid_mouse_decode(&l, (const uint8_t[]){2, 0, 0}, 3, &s) && s.dx == 0 && s.buttons == 0);
    CHECK(!hid_mouse_decode(&l, NULL, 0, &s));

    memset(&s, 0, sizeof(s));
    CHECK(hid_mouse_parse(wide_mouse, sizeof(wide_mouse), &l));
    CHECK(hid_mouse_decode(&l, (const uint8_t[]){0x10, 0x18, 0xfc, 0xe8, 0x03, 0x01}, 6, &s));
    CHECK(s.dx == -1000 && s.dy == 1000 && s.wheel == 1 && s.buttons == 16);

    CHECK(!hid_mouse_parse(keyboard, sizeof(keyboard), &l));
    CHECK(!hid_mouse_parse(tablet, sizeof(tablet), &l));
    /* every truncation and random corruption must be survived (run with the address sanitizer) */
    for (size_t n = 0; n < sizeof(gaming_mouse); ++n) hid_mouse_parse(gaming_mouse, n, &l);
    srand(1);
    for (int i = 0; i < 200000; ++i) {
        uint8_t bad[sizeof(gaming_mouse)], report[16];
        memcpy(bad, gaming_mouse, sizeof(bad));
        for (int k = 0; k < 4; ++k) bad[rand() % sizeof(bad)] = rand();
        for (size_t k = 0; k < sizeof(report); ++k) report[k] = rand();
        if (hid_mouse_parse(bad, sizeof(bad), &l)) hid_mouse_decode(&l, report, rand() % 17, &s);
    }
    printf(failures ? "%d failure(s)\n" : "hid_mouse: all tests passed\n", failures);
    return failures != 0;
}
