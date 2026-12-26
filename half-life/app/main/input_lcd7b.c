/* Input on the LCD-7B: USB keyboard, mouse and game controller, the touch panel and the serial console, read
   once per frame for the engine's polled-input platform interface. Also the board's settings (backlight,
   speaker volume) and the performance overlay. */
#include "common.h"
#include "client.h"
#include "input.h"
#include "keydefs.h"
#include "platform/platform.h"
#include "server.h"
#include "vgui_draw.h"
#include "display.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lcd7b_esp32.h"
#include "ls_theme.h"
#include "profile_esp32.h"
#include "ui_draw.h"
#include "usb_input.h"
#include "waveshare_lcd7b.h"
#include "wifi_link.h"
#include "xash_esp32.h"
#include <stdatomic.h>

static const char *const TAG = "input";

static CVAR_DEFINE_AUTO(p4_brightness, "80", FCVAR_ARCHIVE, "LCD backlight, 5 to 100 percent");
static CVAR_DEFINE_AUTO(p4_volume, "60", FCVAR_ARCHIVE, "speaker amplifier volume, 0 to 100 percent");
static CVAR_DEFINE_AUTO(p4_touch, "2", FCVAR_ARCHIVE, "touch controls in the game: 0 off, 1 on, 2 when no mouse or controller is connected");
static CVAR_DEFINE_AUTO(p4_keyboard, "us", FCVAR_ARCHIVE, "layout for typing text: us or tr (Turkish Q, typed as plain ASCII)");
static CVAR_DEFINE_AUTO(p4_playerlight, "70", FCVAR_ARCHIVE, "least light on other players, 0 to 100 percent; the weapon in the hand gets half");
static CVAR_DEFINE_AUTO(p4_teamcolors, "1", FCVAR_ARCHIVE, "Counter-Strike players wear some orange or blue");
static CVAR_DEFINE_AUTO(p4_stats, "0", FCVAR_ARCHIVE, "performance overlay: 0 off, 1 frame rate, 2 everything");
static CVAR_DEFINE_AUTO(p4_statlog, "0", 0, "seconds between copies of the full overlay on the serial console, 0 off");

bool xash_statlog_on(void) { return p4_statlog.value >= 1; }

/* ---- Keyboard */

enum { USAGE_CTRL = 0xe0, USAGE_SHIFT = 0xe1, USAGE_ALT = 0xe2, USAGE_WIN = 0xe3, USAGE_RIGHT_ALT = 0xe6 };
enum { USAGE_GRAVE = 53, USAGE_CAPS = 57, USAGE_NUM = 83 };

static const uint8_t key_map[] = {
    [40] = K_ENTER, [41] = K_ESCAPE, [42] = K_BACKSPACE, [43] = K_TAB, [44] = K_SPACE, [45] = '-', [46] = '=',
    [47] = '[', [48] = ']', [49] = '\\', [50] = '\\', [51] = ';', [52] = '\'', [53] = '`', [54] = ',', [55] = '.',
    [56] = '/', [57] = K_CAPSLOCK, [71] = K_SCROLLLOCK, [72] = K_PAUSE, [73] = K_INS, [74] = K_HOME,
    [75] = K_PGUP, [76] = K_DEL, [77] = K_END, [78] = K_PGDN, [79] = K_RIGHTARROW, [80] = K_LEFTARROW,
    [81] = K_DOWNARROW, [82] = K_UPARROW, [83] = K_KP_NUMLOCK, [84] = K_KP_SLASH, [85] = '*', [86] = K_KP_MINUS,
    [87] = K_KP_PLUS, [88] = K_KP_ENTER, [89] = K_KP_END, [90] = K_KP_DOWNARROW, [91] = K_KP_PGDN,
    [92] = K_KP_LEFTARROW, [93] = K_KP_5, [94] = K_KP_RIGHTARROW, [95] = K_KP_HOME, [96] = K_KP_UPARROW,
    [97] = K_KP_PGUP, [98] = K_KP_INS, [99] = K_KP_DEL, [100] = '\\', [101] = K_WIN,
};

/* Usages 30 to 56 without the letters: digits row, then the keys around the letters. */
typedef struct { char normal, shift, altgr; } key_chars;
static const key_chars us_chars[] = {
    [30] = {'1', '!'}, {'2', '@'}, {'3', '#'}, {'4', '$'}, {'5', '%'}, {'6', '^'}, {'7', '&'}, {'8', '*'},
    {'9', '('}, {'0', ')'}, [44] = {' ', ' '}, {'-', '_'}, {'=', '+'}, {'[', '{'}, {']', '}'}, {'\\', '|'},
    {'\\', '|'}, {';', ':'}, {'\'', '"'}, {'`', '~'}, {',', '<'}, {'.', '>'}, {'/', '?'}, [100] = {'\\', '|'},
};
static const key_chars tr_chars[] = {
    [30] = {'1', '!', '>'}, {'2', '\''}, {'3', '^', '#'}, {'4', '+', '$'}, {'5', '%'}, {'6', '&'}, {'7', '/', '{'},
    {'8', '(', '['}, {'9', ')', ']'}, {'0', '=', '}'}, [44] = {' ', ' '}, {'*', '?', '\\'}, {'-', '_', '|'},
    {'g', 'G'}, {'u', 'U', '~'}, {',', ';', '`'}, {',', ';', '`'}, {'s', 'S'}, {'i', 'I'}, {'"', 'e', '<'},
    {'o', 'O'}, {'c', 'C'}, {'.', ':'}, [100] = {'<', '>', '|'},
};

static struct {
    bool held[256];
    bool caps, num;
    uint8_t repeat;
    double repeat_at;
} keyboard = {.num = true};

static bool turkish(void) { return !Q_stricmp(p4_keyboard.string, "tr"); }
static bool either(uint8_t usage) { return keyboard.held[usage] || keyboard.held[usage + 4]; }

static int key_of(uint8_t usage)
{
    if (keyboard.num && usage >= 89 && usage <= 98) return usage == 98 ? '0' : '1' + usage - 89;
    if (usage >= 4 && usage <= 29) return 'a' + usage - 4;
    if (usage >= 30 && usage <= 39) return usage == 39 ? '0' : '1' + usage - 30;
    if (usage >= 58 && usage <= 69) return K_F1 + usage - 58;
    return usage < ARRAYSIZE(key_map) ? key_map[usage] : 0;
}

static int char_of(uint8_t usage)
{
    const bool shift = either(USAGE_SHIFT), altgr = keyboard.held[USAGE_RIGHT_ALT];
    if (altgr && turkish() && usage == 20) return '@';  // AltGr+Q
    if (usage >= 4 && usage <= 29) return (shift != keyboard.caps ? 'A' : 'a') + usage - 4;
    if (usage >= 84 && usage <= 87) return "/*-+"[usage - 84];
    if (usage >= 89 && usage <= 99) return keyboard.num ? "1234567890."[usage - 89] : 0;
    const key_chars *chars = turkish() ? tr_chars : us_chars;
    if (usage >= ARRAYSIZE(us_chars)) return 0;
    return altgr && chars[usage].altgr ? chars[usage].altgr : shift ? chars[usage].shift : chars[usage].normal;
}

/* While text is edited the engine wants characters, and keys for everything without one. */
static void key_down(uint8_t usage)
{
    if (host.textmode) {
        // The engine's Ctrl shortcuts (copy, paste, cursor movement) are the control characters.
        if (cls.key_dest != key_game && either(USAGE_CTRL) && !keyboard.held[USAGE_RIGHT_ALT]) {
            if (usage >= 4 && usage <= 29) CL_CharEvent(usage - 3);
            return;
        }
        // The key left of 1 closes the console, except where it is the only way to type a quote.
        const bool console_key = usage == USAGE_GRAVE && cls.key_dest == key_console && !turkish();
        const int character = char_of(usage);
        if (character && !console_key) {
            const char text[2] = {(char)character, 0};
            VGui_ReportTextInput(text);
            CL_CharEvent(character);
            return;
        }
    }
    const int key = key_of(usage);
    if (key) Key_Event(key, true);
}

static void keyboard_event(uint8_t usage, bool down)
{
    if (usage >= USAGE_CTRL && usage < USAGE_CTRL + 8) {
        static const uint8_t keys[] = {K_CTRL, K_SHIFT, K_ALT, K_WIN};
        const uint8_t left = usage & ~4;
        const bool before = either(left);
        keyboard.held[usage] = down;
        if (either(left) != before) Key_Event(keys[left - USAGE_CTRL], down);
        return;
    }
    if (down) {
        if (usage == USAGE_CAPS) keyboard.caps = !keyboard.caps;
        if (usage == USAGE_NUM) keyboard.num = !keyboard.num;
        keyboard.held[usage] = true;
        key_down(usage);
        keyboard.repeat = usage;
        keyboard.repeat_at = host.realtime + 0.4;
    } else {
        keyboard.held[usage] = false;
        const int key = key_of(usage);
        if (key) Key_Event(key, false);
        if (keyboard.repeat == usage) keyboard.repeat = 0;
    }
}

static void keyboard_repeat(void)
{
    if (!keyboard.repeat || cls.key_dest == key_game || host.realtime < keyboard.repeat_at) return;
    key_down(keyboard.repeat);
    keyboard.repeat_at = host.realtime + 0.04;
}

key_modifier_t Platform_GetKeyModifiers(void)
{
    static const key_modifier_t bits[8] = {
        KeyModifier_LeftCtrl, KeyModifier_LeftShift, KeyModifier_LeftAlt, KeyModifier_LeftSuper,
        KeyModifier_RightCtrl, KeyModifier_RightShift, KeyModifier_RightAlt, KeyModifier_RightSuper,
    };
    key_modifier_t result = KeyModifier_None;
    for (int i = 0; i < 8; ++i)
        if (keyboard.held[USAGE_CTRL + i]) SetBits(result, bits[i]);
    if (keyboard.num) SetBits(result, KeyModifier_NumLock);
    if (keyboard.caps) SetBits(result, KeyModifier_CapsLock);
    return result;
}

/* The engine's own on-screen keyboard (osk_enable) covers playing without a USB keyboard. */
void Platform_EnableTextInput(qboolean enable, int x, int y, int w, int h)
{
    (void)enable; (void)x; (void)y; (void)w; (void)h;
}

/* ---- Mouse */

static struct {
    int count;
    bool grab;
    float move_x, move_y;      // for the game, since the last Platform_MouseMove
    float x, y;                // cursor in game pixels
    VGUI_DefaultCursor cursor;
} mouse = {.x = LAKESHARK_RENDER_WIDTH / 2, .y = LAKESHARK_RENDER_HEIGHT / 2, .cursor = dc_arrow};

void lcd7b_cursor_resized(float scale_x, float scale_y)
{
    mouse.x *= scale_x;
    mouse.y *= scale_y;
}

static void mouse_motion(void)
{
    int dx, dy;
    usb_input_motion(&dx, &dy);
    if (!dx && !dy) return;
    mouse.move_x += dx;
    mouse.move_y += dy;
    if (mouse.grab) return;
    // One count is one pixel of the panel, whatever the rendering resolution.
    mouse.x = bound(0.0f, mouse.x + dx * (float)GAME_WIDTH / LCD7B_WIDTH, GAME_WIDTH - 1.0f);
    mouse.y = bound(0.0f, mouse.y + dy * (float)GAME_WIDTH / LCD7B_WIDTH, GAME_HEIGHT - 1.0f);
}

void Platform_MouseMove(float *x, float *y)
{
    *x = mouse.move_x;
    *y = mouse.move_y;
    mouse.move_x = mouse.move_y = 0;
}

void GAME_EXPORT Platform_GetMousePos(int *x, int *y)
{
    if (x) *x = mouse.x;
    if (y) *y = mouse.y;
}

void GAME_EXPORT Platform_SetMousePos(int x, int y)
{
    mouse.x = bound(0, x, GAME_WIDTH - 1);
    mouse.y = bound(0, y, GAME_HEIGHT - 1);
}

qboolean Platform_GetMouseGrab(void) { return mouse.grab; }
void Platform_SetMouseGrab(qboolean enable)
{
    if (mouse.grab == enable) return;
    mouse.grab = enable;
    mouse.move_x = mouse.move_y = 0;  // motion of the menu cursor must not turn the player
}
qboolean Platform_MouseConnected(void) { return mouse.count > 0; }
void Platform_SetCursorType(VGUI_DefaultCursor type) { mouse.cursor = type; }
void Platform_DrawCursor(void) { }  // drawn on the finished frame, see xash_draw_controls

static void mouse_button(int button, bool down)
{
    static double last;
    static int last_button;
    int value = down;
    if (down) {
        if (button == last_button && host.realtime - last < 0.4) value = 2;  // the menu's double click
        last = value == 2 ? 0 : host.realtime;
        last_button = button;
    }
    IN_MouseEvent(button, value);
}

static void draw_cursor(uint16_t *pixels)
{
    // Rows of outline (#) and fill (.); the tip is the hot spot.
    static const char small[][9] = {
        "#       ", "##      ", "#.#     ", "#..#    ", "#...#   ", "#....#  ", "#.....# ", "#..#### ", "#.#.#   ",
        "## #.#  ", "    ##  "};
    if (!mouse.count || mouse.grab || mouse.cursor == dc_none) return;
    const int scale = GAME_WIDTH >= 512 ? GAME_WIDTH / 512 + 1 : 1;
    for (int row = 0; row < (int)ARRAYSIZE(small) * scale; ++row) {
        for (int column = 0; column < 8 * scale; ++column) {
            const char c = small[row / scale][column / scale];
            const int x = (int)mouse.x + column, y = (int)mouse.y + row;
            if (c != ' ' && x < GAME_WIDTH && y < GAME_HEIGHT) pixels[y * GAME_WIDTH + x] = c == '#' ? 0 : 0xffff;
        }
    }
}

/* ---- Touch */

static struct {
    bool ready;
    struct { bool down, seen; float x, y; } finger[16];
} touch;

static void touch_update(void)
{
    lcd7b_touch points[LCD7B_MAX_TOUCHES];
    const int count = touch.ready ? lcd7b_touch_read(points) : -1;
    if (count < 0) return;
    int left, top, width, height;
    game_display_view(&left, &top, &width, &height);
    for (int i = 0; i < (int)ARRAYSIZE(touch.finger); ++i) touch.finger[i].seen = false;
    for (int i = 0; i < count; ++i) {
        const int id = points[i].id;
        const float x = bound(0.0f, (points[i].x - left) / (float)width, 1.0f);
        const float y = bound(0.0f, (points[i].y - top) / (float)height, 1.0f);
        const float dx = x - touch.finger[id].x, dy = y - touch.finger[id].y;
        const bool was_down = touch.finger[id].down;
        touch.finger[id].down = touch.finger[id].seen = true;
        touch.finger[id].x = x;
        touch.finger[id].y = y;
        if (!was_down) IN_TouchEvent(event_down, id, x, y, 0, 0);
        else if (dx || dy) IN_TouchEvent(event_motion, id, x, y, dx, dy);
    }
    for (int id = 0; id < (int)ARRAYSIZE(touch.finger); ++id) {
        if (!touch.finger[id].down || touch.finger[id].seen) continue;
        touch.finger[id].down = false;
        IN_TouchEvent(event_up, id, touch.finger[id].x, touch.finger[id].y, 0, 0);
    }
}

/* ---- Game controller */

static uint32_t pad_held;  // bit per entry of pad_keys

static const uint8_t pad_keys[] = {
    K_A_BUTTON, K_B_BUTTON, K_X_BUTTON, K_Y_BUTTON, K_L1_BUTTON, K_R1_BUTTON, K_BACK_BUTTON, K_START_BUTTON,
    K_LSTICK, K_RSTICK, K_MODE_BUTTON, K_JOY1, K_JOY2, K_DPAD_UP, K_DPAD_RIGHT, K_DPAD_DOWN, K_DPAD_LEFT,
};
enum { PAD_A, PAD_B, PAD_X, PAD_Y, PAD_L1, PAD_R1, PAD_BACK, PAD_START, PAD_L3, PAD_R3, PAD_MODE, PAD_L2, PAD_R2,
       PAD_UP, PAD_RIGHT, PAD_DOWN, PAD_LEFT };

/* HID only numbers the buttons. The two orders in wide use can be told apart by the number of buttons. */
static uint32_t pad_buttons(uint32_t buttons)
{
    static const uint8_t playstation[] = {PAD_X, PAD_A, PAD_B, PAD_Y, PAD_L1, PAD_R1, PAD_L2, PAD_R2, PAD_BACK,
                                          PAD_START, PAD_L3, PAD_R3, PAD_MODE};
    static const uint8_t xbox[] = {PAD_A, PAD_B, PAD_X, PAD_Y, PAD_L1, PAD_R1, PAD_BACK, PAD_START, PAD_L3, PAD_R3,
                                   PAD_MODE};
    static uint32_t seen;
    seen |= buttons;
    const bool many = seen >> 11;
    const uint8_t *order = many ? playstation : xbox;
    const int count = many ? ARRAYSIZE(playstation) : ARRAYSIZE(xbox);
    uint32_t result = 0;
    for (int i = 0; i < count; ++i)
        if (buttons >> i & 1) result |= 1u << order[i];
    return result;
}

static short dead_zone(int value)
{
    enum { ZONE = 4000 };
    if (abs(value) < ZONE) return 0;
    value = (value - (value > 0 ? ZONE : -ZONE)) * 32767 / (32767 - ZONE);
    return bound(-32767, value, 32767);
}

static void pad_update(bool connected)
{
    HidGamepadState state;
    uint8_t axes = 0;
    uint32_t held = 0;
    short stick[4] = {0};
    if (connected && usb_input_gamepad(&state, &axes)) {
        held = pad_buttons(state.buttons);
        if (state.hat >= 0) {
            static const uint8_t hat[8] = {1, 3, 2, 6, 4, 12, 8, 9};  // up 1, right 2, down 4, left 8
            held |= (uint32_t)hat[state.hat & 7] << PAD_UP;
        }
        const bool z_stick = axes >> HGP_Z & axes >> HGP_RZ & 1;
        stick[0] = dead_zone(state.axis[HGP_X]);
        stick[1] = dead_zone(state.axis[HGP_Y]);
        stick[2] = dead_zone(state.axis[z_stick ? HGP_RZ : HGP_RY]);
        stick[3] = dead_zone(state.axis[z_stick ? HGP_Z : HGP_RX]);
    } else if (!pad_held) return;
    Joy_AxisMotionEvent(JOY_AXIS_SIDE, stick[0]);
    Joy_AxisMotionEvent(JOY_AXIS_FWD, stick[1]);
    Joy_AxisMotionEvent(JOY_AXIS_PITCH, stick[2]);
    Joy_AxisMotionEvent(JOY_AXIS_YAW, stick[3]);
    for (int i = 0; i < (int)ARRAYSIZE(pad_keys); ++i)
        if ((held ^ pad_held) >> i & 1) Key_Event(pad_keys[i], held >> i & 1);
    pad_held = held;
}

int Platform_JoyInit(void) { return 0; }
void Platform_JoyShutdown(void) { }
void Platform_CalibrateGamepadGyro(void) { }

/* ---- Serial console: each line is a console command */

static void serial_update(void)
{
    static char line[256];
    static size_t length;
    uint8_t bytes[64];
    const int count = uart_read_bytes(UART_NUM_0, bytes, sizeof(bytes), 0);
    for (int i = 0; i < count; ++i) {
        if (bytes[i] != '\r' && bytes[i] != '\n') {
            if (length < sizeof(line) - 1) line[length++] = bytes[i];
            continue;
        }
        line[length] = 0;
        if (length) Cbuf_AddTextf("%s\n", line);
        length = 0;
    }
}

/* ---- Once per frame */

void xash_input_init(void)
{
    const esp_err_t usb = usb_input_start(1);
    if (usb != ESP_OK) ESP_LOGW(TAG, "USB input: %s", esp_err_to_name(usb));
    const esp_err_t panel = lcd7b_touch_init();
    touch.ready = panel == ESP_OK;
    if (!touch.ready) ESP_LOGW(TAG, "Touch panel: %s", esp_err_to_name(panel));
    const esp_err_t serial = uart_driver_install(UART_NUM_0, 512, 0, 0, NULL, 0);
    if (serial != ESP_OK) ESP_LOGW(TAG, "Serial console: %s", esp_err_to_name(serial));
}

static void release_everything(void)
{
    memset(keyboard.held, 0, sizeof(keyboard.held));
    keyboard.repeat = 0;
    pad_held = 0;
    Key_ClearStates();
    IN_ClearMouseState();
}

static void devices_changed(int keyboards, int pads)
{
    static int last = -1;
    static float last_choice = -1;
    static bool pending;
    const bool aims = mouse.count && !m_ignore.value;  // some servers forbid the mouse
    const int now = (keyboards > 0) | (mouse.count > 0) << 1 | (pads > 0) << 2 | aims << 3;
    const bool changed = now != last || last_choice != p4_touch.value;
    if (!changed && !pending) return;
    const bool wanted = p4_touch.value >= 2 ? !aims && !pads : p4_touch.value > 0;
    // The engine locks the setting while on a server; it follows when the player leaves.
    pending = FBitSet(touch_enable.flags, FCVAR_READ_ONLY) && !touch_enable.value == wanted;
    if (!pending) Cvar_SetValue("touch_enable", wanted);
    if (!changed) return;
    ESP_LOGI(TAG, "%d keyboards, %d mice%s, %d controllers", keyboards, mouse.count, mouse.count && !aims ? " (off)" : "",
             pads);
    last = now;
    last_choice = p4_touch.value;
    Cvar_SetValue("osk_enable", keyboards == 0);
}

void Platform_RunEvents(void)
{
    if (usb_input_overflowed()) release_everything();
    int keyboards, pads;
    usb_input_counts(&keyboards, &mouse.count, &pads);
    if (touch.ready) devices_changed(keyboards, pads);
    mouse_motion();
    usb_input_event event;
    while (usb_input_next(&event)) {
        // Turned off for a server that forbids it, the mouse still works in the menu. A button let go always counts.
        if (m_ignore.value && cls.key_dest == key_game && event.value
            && (event.type == USB_INPUT_BUTTON || event.type == USB_INPUT_WHEEL)) continue;
        if (event.type == USB_INPUT_KEY) keyboard_event(event.code, event.value);
        else if (event.type == USB_INPUT_BUTTON && event.code < 5) mouse_button(event.code, event.value);
        else if (event.type == USB_INPUT_WHEEL)
            for (int i = abs(event.value); i > 0; --i) IN_MWheelEvent(event.value > 0 ? 1 : -1);
    }
    keyboard_repeat();
    pad_update(pads > 0);
    touch_update();
    serial_update();
}

/* ---- Settings */

static atomic_bool muted;

unsigned xash_brightness(void)
{
    // Before the engine has registered the variable its value is 0.
    return p4_brightness.value ? bound(5, (int)p4_brightness.value, 100) : 80;
}

unsigned xash_audio_volume(void) { return bound(0, (int)p4_volume.value, 100); }
bool xash_audio_muted(void) { return atomic_load_explicit(&muted, memory_order_relaxed); }
void xash_set_audio_muted(bool value) { atomic_store_explicit(&muted, value, memory_order_relaxed); }
void xash_mute_session(void) { xash_set_audio_muted(true); }

/* The board is switched off, not left: write what was changed while still in the menu or the console.
   Not in the middle of a game, where writing to the card would stop the picture for a moment. */
static double settings_changed;

void xash_settings_changed(void) { settings_changed = host.realtime; }

static void save_settings(void)
{
    static bool started;
    if (!started) {  // the changes so far came from the files themselves
        started = true;
        settings_changed = 0;
    }
    if (!settings_changed || host.realtime - settings_changed < 1.0) return;
    if (cls.key_dest == key_game || (cls.state != ca_active && cls.state != ca_disconnected)) return;
    settings_changed = 0;
    Host_WriteConfig();
    Host_WriteVideoConfig();
    Touch_WriteConfig();
}

/* Called at the start of each input frame of the client. */
void xash_input_frame(void)
{
    save_settings();
    static unsigned brightness, volume = ~0u;
    if (xash_brightness() != brightness) {
        brightness = xash_brightness();
        game_display_brightness(brightness);
    }
    if (xash_audio_volume() != volume) {
        volume = xash_audio_volume();
        xash_apply_audio_volume(volume);
    }
    xash_player_light = bound(0, (int)p4_playerlight.value, 100);
    xash_team_colors = p4_teamcolors.value != 0;
    // A local server answers within the same frame, so prediction only costs time there.
    static int local = -1;
    if (local != SV_Active()) {
        local = SV_Active();
        Cvar_SetValue("cl_nopred", local);
    }
    xash_model_cache_keep_free(768 * 1024);
}

void xash_consume_look(float *pitch, float *yaw) { (void)pitch; (void)yaw; }
void xash_note_save(const char *name) { (void)name; }

/* ---- Performance overlay */

enum { STAT_LINES = 11, STAT_COLUMNS = 40 };
static char stat_text[STAT_LINES][STAT_COLUMNS];
static int stat_count;

static void stat_line(const char *format, ...) FORMAT_CHECK(1);
static void stat_line(const char *format, ...)
{
    if (stat_count == STAT_LINES) return;
    va_list args;
    va_start(args, format);
    vsnprintf(stat_text[stat_count++], STAT_COLUMNS, format, args);
    va_end(args);
}

static unsigned kib(size_t bytes) { return bytes / 1024; }

static void stats_collect(unsigned frames, int64_t elapsed, unsigned worst_us)
{
    stat_count = 0;
    stat_line("%.1f FPS  %.1f ms  worst %.0f", frames * 1e6 / elapsed, elapsed / 1000.0 / frames, worst_us / 1000.0);

    static configRUN_TIME_COUNTER_TYPE idle_before[2];
    int load[2];
    for (int core = 0; core < 2; ++core) {
        const configRUN_TIME_COUNTER_TYPE idle = ulTaskGetIdleRunTimeCounterForCore(core);
        load[core] = bound(0, 100 - (int)((int64_t)(configRUN_TIME_COUNTER_TYPE)(idle - idle_before[core]) * 100 / elapsed), 100);
        idle_before[core] = idle;
    }
    stat_line("CPU0 %d%%  CPU1 %d%%", load[0], load[1]);

    const uint32_t sram = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, psram = MALLOC_CAP_SPIRAM;
    stat_line("SRAM %uK min %uK blk %uK", kib(heap_caps_get_free_size(sram)),
              kib(heap_caps_get_minimum_free_size(sram)), kib(heap_caps_get_largest_free_block(sram)));
    stat_line("PSRAM %uK min %uK blk %uK", kib(heap_caps_get_free_size(psram)),
              kib(heap_caps_get_minimum_free_size(psram)), kib(heap_caps_get_largest_free_block(psram)));

    static unsigned loads_before;
    unsigned models, loads;
    xash_model_cache_stats(&models, &loads);
    stat_line("models %u in memory  %u read", models, loads - loads_before);
    loads_before = loads;

    if (cls.state == ca_active) {
        const flow_t *in = &cls.netchan.flow[FLOW_INCOMING], *out = &cls.netchan.flow[FLOW_OUTGOING];
        const int ping = cl.frames[cls.netchan.incoming_acknowledged & CL_UPDATE_MASK].latency * 1000;
        stat_line("ping %d  loss %d%%  in %.1f out %.1fK/s", Q_max(ping, 0), (int)cls.packet_loss,
                  in->avgkbytespersec, out->avgkbytespersec);
    }
#ifdef LAKESHARK_XASH_DIAGNOSTICS
    static uint64_t before[PROFILE_PHASES];
    float ms[PROFILE_PHASES];
    for (int i = 0; i < PROFILE_PHASES; ++i) {
        const uint64_t total = xash_profile_total(i);
        ms[i] = (total - before[i]) / 1000.0f / frames;
        before[i] = total;
    }
    stat_line("world %.1f  models %.1f  blit %.1f", ms[PROFILE_WORLD], ms[PROFILE_ENTITIES], ms[PROFILE_BLIT]);
    stat_line("view %.1f  lcd %.1f  scale %.1f", ms[PROFILE_VIEW], ms[PROFILE_DISPLAY], game_display_scale_us() / 1000.0f);
    stat_line("audio %.1f  net %.1f  pred %.1f", ms[PROFILE_AUDIO], ms[PROFILE_RECEIVE], ms[PROFILE_PREDICT]);
    stat_line("server %.1f  client %.1f", ms[PROFILE_SERVER], ms[PROFILE_CLIENT_DLL]);
    // The five-second report in video_esp32.c starts these counters over.
    static unsigned hits_before, rebuilds_before;
    if (xash_surface_cache_hits < hits_before) hits_before = 0;
    if (xash_surface_cache_rebuilds < rebuilds_before) rebuilds_before = 0;
    stat_line("surfaces %u cached  %u built", (xash_surface_cache_hits - hits_before) / frames,
              (xash_surface_cache_rebuilds - rebuilds_before) / frames);
    hits_before = xash_surface_cache_hits;
    rebuilds_before = xash_surface_cache_rebuilds;
#endif
}

static void draw_stats(uint16_t *pixels)
{
    static int64_t window, previous, logged;
    static unsigned frames, worst;
    const int64_t now = esp_timer_get_time();
    if (!window) window = previous = logged = now;
    worst = Q_max(worst, (unsigned)(now - previous));
    previous = now;
    ++frames;
    if (now - window >= 500000) {
        stats_collect(frames, now - window, worst);
        window = now;
        frames = worst = 0;
        if (p4_statlog.value >= 1 && now - logged >= p4_statlog.value * 1000000) {
            logged = now;
            for (int i = 0; i < stat_count; ++i) ESP_LOGI("stats", "%s", stat_text[i]);
        }
    }
    const int lines = p4_stats.value >= 2 ? stat_count : p4_stats.value > 0 ? Q_min(stat_count, 1) : 0;
    for (int i = 0; i < lines; ++i) {
        const int width = (int)strlen(stat_text[i]) * 7 + 4;
        for (int y = 2 + i * 13; y < 15 + i * 13 && y < GAME_HEIGHT; ++y)
            for (int x = 2; x < 2 + width && x < GAME_WIDTH; ++x) {
                uint16_t *pixel = &pixels[y * GAME_WIDTH + x];
                *pixel = *pixel >> 2 & 0x39e7;
            }
        ui_t11(pixels, 4, 3 + i * 13, stat_text[i], 0xffff);
    }
}

/* On the finished frame, right before it goes to the panel. */
void xash_draw_controls(uint16_t *pixels)
{
    draw_stats(pixels);
    draw_cursor(pixels);
}

/* ---- Measurement commands */

#ifdef LAKESHARK_XASH_DIAGNOSTICS
void xash_pc_profile(bool start);

static void capture_f(void) { xash_capture_frame(); }
static void bench_f(void) { xash_benchmark_start(Cmd_Argc() > 1 ? Q_atoi(Cmd_Argv(1)) : 300); }
static void ahead_f(void) { xash_read_ahead(Q_atoi(Cmd_Argv(1)) != 0); }
static void serial_f(void) { xash_serial = Q_atoi(Cmd_Argv(1)); }
static void pcprofile_f(void) { xash_pc_profile(Q_atoi(Cmd_Argv(1)) != 0); }
#endif

void lcd7b_register_input(void)
{
    ui_pal = ls_theme_amber.palette;
    convar_t *const variables[] = {&p4_brightness, &p4_volume, &p4_touch, &p4_keyboard, &p4_playerlight, &p4_teamcolors, &p4_stats, &p4_statlog};
    for (size_t i = 0; i < ARRAYSIZE(variables); ++i) Cvar_RegisterVariable(variables[i]);
#ifdef LAKESHARK_XASH_DIAGNOSTICS
    Cmd_AddRestrictedCommand("p4_capture", capture_f, "send the next frame over the serial console as raw RGB565");
    Cmd_AddRestrictedCommand("p4_bench", bench_f, "p4_bench [frames]: time every frame and log the result");
    Cmd_AddRestrictedCommand("p4_ahead", ahead_f, "p4_ahead 0: without the read-ahead of the second cache, to compare");
    Cmd_AddRestrictedCommand("p4_serial", serial_f, "p4_serial 1: draw everything at once instead of leaving it to core 1");
    Cmd_AddRestrictedCommand("p4_pcprofile", pcprofile_f, "p4_pcprofile 1 starts, 0 prints where core 0 spends its time");
#endif
}
