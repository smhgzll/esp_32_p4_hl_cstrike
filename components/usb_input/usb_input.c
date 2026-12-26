/* The host library is installed with the root port off, the HID driver registers, and only then the port is
   powered: a client that registers later never hears about a device that is already there. */
#include "usb_input.h"
#include "hid_mouse.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "usb/hid.h"
#include "usb/hid_host.h"
#include "usb/hid_usage_keyboard.h"
#include "usb/usb_host.h"
#include <stdatomic.h>
#include <string.h>

static const char *TAG = "usb_input";
enum { MAX_INTERFACES = 8, QUEUE_LENGTH = 128 };
typedef enum { KIND_NONE, KIND_KEYBOARD, KIND_MOUSE, KIND_GAMEPAD } kind_t;

typedef struct {
    hid_host_device_handle_t handle;
    kind_t kind;
    uint8_t keys[8];
    hid_mouse_layout mouse;
    hid_mouse_state mouse_state;
    HidGamepadLayout *pad;
    HidGamepadState pad_state;
} interface_t;

static interface_t interfaces[MAX_INTERFACES];
static SemaphoreHandle_t lock;
static QueueHandle_t events, connections;
static atomic_int motion_x, motion_y;
static atomic_bool overflowed;

#if CONFIG_USB_HOST_HUBS_SUPPORTED
#include "ext_hub.h"
#include "ext_port.h"
/* ESP-IDF 5.5 resets the port of a hub as soon as something touches the contacts (its IDF-10071). A keyboard plugged in
   while the game runs then doesn't answer, and the port stays off until it is plugged in again. USB 2.0, 7.1.7.3 asks
   for 100 ms of a steady connection first. */
#define HUB_PORT_SETTLE_MS 150
esp_err_t __real_ext_hub_request(ext_port_hdl_t port, ext_port_parent_request_data_t *data, void *arg);
esp_err_t __wrap_ext_hub_request(ext_port_hdl_t port, ext_port_parent_request_data_t *data, void *arg)
{
    if (data && data->type == EXT_PORT_PARENT_REQ_CONTROL && data->control.req == USB_B_REQUEST_HUB_SET_PORT_FEATURE
        && data->control.feature == USB_FEATURE_PORT_RESET) vTaskDelay(pdMS_TO_TICKS(HUB_PORT_SETTLE_MS));
    return __real_ext_hub_request(port, data, arg);
}
#endif

#if CONFIG_USB_INPUT_FORCE_FULL_SPEED
#include "hal/usb_dwc_hal.h"
#include "hal/usb_dwc_ll.h"
#include "hcd.h"
/* The register takes the setting only in host mode, which the controller enters some milliseconds after the driver
   has asked for it: too late for usb_dwc_hal_init. The speed is agreed on during the reset of the port, so it is set
   before each one; that covers the driver's own reset of the controller after a disconnection as well. */
static usb_dwc_dev_t *controller;
void __real_usb_dwc_hal_init(usb_dwc_hal_context_t *hal, int port_id);
void __wrap_usb_dwc_hal_init(usb_dwc_hal_context_t *hal, int port_id)
{
    __real_usb_dwc_hal_init(hal, port_id);
    controller = hal->dev;
}
esp_err_t __real_hcd_port_command(hcd_port_handle_t port, hcd_port_cmd_t command);
esp_err_t __wrap_hcd_port_command(hcd_port_handle_t port, hcd_port_cmd_t command)
{
    if (controller && command == HCD_PORT_CMD_RESET) {
        usb_dwc_ll_hcfg_set_fsls_supp_only(controller);
        if (!controller->hcfg_reg.fslssupp) ESP_LOGW(TAG, "full speed not set: devices behind a hub won't work");
    }
    return __real_hcd_port_command(port, command);
}
#endif

static void post(uint8_t type, uint8_t code, int value, uint8_t mods)
{
    const usb_input_event event = {.type = type, .code = code, .value = (int8_t)value, .mods = mods};
    if (xQueueSend(events, &event, 0) != pdTRUE) atomic_store(&overflowed, true);
}

static bool holds(const uint8_t report[8], uint8_t usage)
{
    return memchr(report + 2, usage, 6) != NULL;
}

static void keyboard_report(interface_t *f, const uint8_t report[8])
{
    if (report[2] == HID_KEY_ROLLOVER) return;  // more keys than the report can name: keep the last state
    const uint8_t mods = report[0], changed = mods ^ f->keys[0];
    for (int i = 0; i < 8; ++i)
        if (changed >> i & 1) post(USB_INPUT_KEY, 0xe0 + i, mods >> i & 1, mods);
    for (int i = 2; i < 8; ++i)
        if (f->keys[i] > HID_KEY_ERROR_UNDEFINED && !holds(report, f->keys[i]))
            post(USB_INPUT_KEY, f->keys[i], 0, mods);
    for (int i = 2; i < 8; ++i)
        if (report[i] > HID_KEY_ERROR_UNDEFINED && !holds(f->keys, report[i]))
            post(USB_INPUT_KEY, report[i], 1, mods);
    memcpy(f->keys, report, 8);
}

static void mouse_buttons(interface_t *f, uint8_t buttons)
{
    const uint8_t changed = buttons ^ f->mouse_state.buttons;
    for (int i = 0; i < HID_MOUSE_BUTTONS; ++i)
        if (changed >> i & 1) post(USB_INPUT_BUTTON, i, buttons >> i & 1, 0);
    f->mouse_state.buttons = buttons;
}

static interface_t *find(hid_host_device_handle_t handle)
{
    for (int i = 0; i < MAX_INTERFACES; ++i)
        if (interfaces[i].handle == handle) return &interfaces[i];
    return NULL;
}

// On the HID driver's task.
static void on_interface(hid_host_device_handle_t handle, const hid_host_interface_event_t event, void *arg)
{
    (void)arg;
    xSemaphoreTake(lock, portMAX_DELAY);
    interface_t *f = find(handle);
    if (event == HID_HOST_INTERFACE_EVENT_INPUT_REPORT && f) {
        uint8_t report[64];
        size_t length = 0;
        if (hid_host_device_get_raw_input_report_data(handle, report, sizeof(report), &length) == ESP_OK) {
            if (f->kind == KIND_KEYBOARD && length >= 8) {
                keyboard_report(f, report);
            } else if (f->kind == KIND_MOUSE) {
                hid_mouse_state next = f->mouse_state;
                if (hid_mouse_decode(&f->mouse, report, length, &next)) {
                    if (next.dx) atomic_fetch_add(&motion_x, next.dx);
                    if (next.dy) atomic_fetch_add(&motion_y, next.dy);
                    mouse_buttons(f, next.buttons);
                    if (next.wheel) post(USB_INPUT_WHEEL, 0, next.wheel > 0 ? 1 : -1, 0);
                }
            } else if (f->kind == KIND_GAMEPAD) {
                hid_gamepad_decode(f->pad, report, length, &f->pad_state);
            }
        }
    } else if (event == HID_HOST_INTERFACE_EVENT_DISCONNECTED) {
        if (f) {
            // Release what the device was holding, so nothing stays pressed in the game.
            static const uint8_t released[8];
            if (f->kind == KIND_KEYBOARD) keyboard_report(f, released);
            else if (f->kind == KIND_MOUSE) mouse_buttons(f, 0);
            if (f->kind != KIND_NONE) ESP_LOGI(TAG, "device removed");
            heap_caps_free(f->pad);
            memset(f, 0, sizeof(*f));
        }
        xSemaphoreGive(lock);
        hid_host_device_close(handle);
        return;
    }
    xSemaphoreGive(lock);
}

static void on_driver(hid_host_device_handle_t handle, const hid_host_driver_event_t event, void *arg)
{
    (void)arg;
    // Opening needs control transfers, which must not run on the driver's own task.
    if (event == HID_HOST_DRIVER_EVENT_CONNECTED) xQueueSend(connections, &handle, 0);
}

static void connect(hid_host_device_handle_t handle)
{
    hid_host_dev_params_t params;
    if (hid_host_device_get_params(handle, &params) != ESP_OK) return;
    xSemaphoreTake(lock, portMAX_DELAY);
    interface_t *f = find(NULL);
    if (f) f->handle = handle;
    xSemaphoreGive(lock);
    if (!f) {
        ESP_LOGW(TAG, "too many HID interfaces, one ignored");
        return;
    }
    const hid_host_device_config_t config = {.callback = on_interface};
    esp_err_t result = hid_host_device_open(handle, &config);
    if (result != ESP_OK) {
        ESP_LOGW(TAG, "device %u interface %u: %s", params.addr, params.iface_num, esp_err_to_name(result));
        xSemaphoreTake(lock, portMAX_DELAY);
        memset(f, 0, sizeof(*f));
        xSemaphoreGive(lock);
        return;
    }

    kind_t kind = KIND_NONE;
    const char *name = "not an input device we use";
    if (params.sub_class == HID_SUBCLASS_BOOT_INTERFACE && params.proto == HID_PROTOCOL_KEYBOARD) {
        kind = KIND_KEYBOARD;
        name = "keyboard";
        hid_class_request_set_protocol(handle, HID_REPORT_PROTOCOL_BOOT);
        hid_class_request_set_idle(handle, 0, 0);
    } else {
        size_t length = 0;
        const uint8_t *descriptor = hid_host_get_report_descriptor(handle, &length);
        if (descriptor && hid_mouse_parse(descriptor, length, &f->mouse)) {
            kind = KIND_MOUSE;
            name = "mouse";
            if (params.sub_class == HID_SUBCLASS_BOOT_INTERFACE)
                hid_class_request_set_protocol(handle, HID_REPORT_PROTOCOL_REPORT);
        } else if (descriptor) {
            f->pad = heap_caps_malloc(sizeof(*f->pad), MALLOC_CAP_SPIRAM);
            if (f->pad && hid_gamepad_parse(descriptor, length, f->pad)) {
                kind = KIND_GAMEPAD;
                name = "game controller";
                hid_gamepad_reset(&f->pad_state);
            }
        }
    }
    f->kind = kind;
    // An unused interface is closed again: its endpoint would keep one of the 16 host channels.
    result = kind == KIND_NONE ? ESP_ERR_NOT_SUPPORTED : hid_host_device_start(handle);
    ESP_LOGI(TAG, "device %u interface %u: %s%s", params.addr, params.iface_num, name,
             kind != KIND_NONE && result != ESP_OK ? " (did not start)" : "");
    if (result != ESP_OK) hid_host_device_close(handle);  // its DISCONNECTED event frees the slot
}

static void connect_task(void *arg)
{
    (void)arg;
    hid_host_device_handle_t handle;
    for (;;)
        if (xQueueReceive(connections, &handle, portMAX_DELAY) == pdTRUE) connect(handle);
}

static void library_task(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t flags;
        usb_host_lib_handle_events(portMAX_DELAY, &flags);
    }
}

esp_err_t usb_input_start(int core)
{
    if (lock) return ESP_OK;
    events = xQueueCreate(QUEUE_LENGTH, sizeof(usb_input_event));
    connections = xQueueCreate(MAX_INTERFACES, sizeof(hid_host_device_handle_t));
    lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(events && connections && lock, ESP_ERR_NO_MEM, TAG, "no memory");
    const usb_host_config_t host = {.root_port_unpowered = true, .intr_flags = ESP_INTR_FLAG_LEVEL1};
    ESP_RETURN_ON_ERROR(usb_host_install(&host), TAG, "USB host");
    ESP_RETURN_ON_FALSE(xTaskCreatePinnedToCore(library_task, "usb_lib", 4096, NULL, 10, NULL, core) == pdPASS &&
                        xTaskCreatePinnedToCore(connect_task, "usb_open", 4096, NULL, 4, NULL, core) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "tasks");
    const hid_host_driver_config_t hid = {
        .create_background_task = true, .task_priority = 6, .stack_size = 4096, .core_id = core,
        .callback = on_driver,
    };
    ESP_RETURN_ON_ERROR(hid_host_install(&hid), TAG, "HID driver");
    return usb_host_lib_set_root_port_power(true);
}

bool usb_input_next(usb_input_event *event)
{
    return events && xQueueReceive(events, event, 0) == pdTRUE;
}

bool usb_input_overflowed(void)
{
    return atomic_exchange(&overflowed, false);
}

void usb_input_motion(int *dx, int *dy)
{
    *dx = atomic_exchange(&motion_x, 0);
    *dy = atomic_exchange(&motion_y, 0);
}

bool usb_input_gamepad(HidGamepadState *state, uint8_t *axes)
{
    bool found = false;
    if (!lock) return false;
    xSemaphoreTake(lock, portMAX_DELAY);
    for (int i = 0; i < MAX_INTERFACES && !found; ++i) {
        if (interfaces[i].kind != KIND_GAMEPAD) continue;
        *state = interfaces[i].pad_state;
        if (axes) *axes = interfaces[i].pad->axes;
        found = true;
    }
    xSemaphoreGive(lock);
    return found;
}

void usb_input_counts(int *keyboards, int *mice, int *gamepads)
{
    int counts[4] = {0};
    if (lock) {
        xSemaphoreTake(lock, portMAX_DELAY);
        for (int i = 0; i < MAX_INTERFACES; ++i) ++counts[interfaces[i].kind];
        xSemaphoreGive(lock);
    }
    *keyboards = counts[KIND_KEYBOARD];
    *mice = counts[KIND_MOUSE];
    *gamepads = counts[KIND_GAMEPAD];
}
