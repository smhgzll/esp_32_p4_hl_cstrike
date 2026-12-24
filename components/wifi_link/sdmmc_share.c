/* The ESP32-P4's SDMMC controller serves two slots on this board: the microSD card (slot 0) and the ESP32-C6
 * Wi-Fi coprocessor (slot 1, esp_hosted over SDIO). Three rules keep them from breaking each other
 * (from the P4-DOS project, MIT, where it was tested on this board):
 *  - the controller is initialised once and never deinitialised: sdmmc_host_init() a second time succeeds,
 *    sdmmc_host_deinit() does nothing (either side calling it would cut the other off);
 *  - card operations and SDIO transfers never interleave: one recursive lock around each SD sector operation
 *    and each SDIO register or block transfer (not around the wait for the C6's interrupt);
 *  - a C6 that does not answer only costs Wi-Fi: esp_hosted's SDIO read task would return from its task
 *    function after a failed card init, which aborts the firmware; it ends itself instead.
 * The functions are wrapped at link time (-Wl,--wrap, see CMakeLists.txt). */
#include <stdbool.h>

#include "driver/sdmmc_host.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"

#include "wifi_link_internal.h"

static const char *TAG = "sdmmc_share";
static SemaphoreHandle_t s_lock;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile int s_coproc = 0;   /* 0 not yet known, 1 answered, -1 did not answer */

/* esp_hosted's constructor runs before the scheduler starts, when there is nobody to exclude (and a mutex
 * cannot be taken yet) */
static bool lock(void)
{
    if (xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED)
        return false;
    if (!s_lock) {
        SemaphoreHandle_t l = xSemaphoreCreateRecursiveMutex();
        portENTER_CRITICAL_SAFE(&s_mux);
        if (!s_lock) {
            s_lock = l;
            l = NULL;
        }
        portEXIT_CRITICAL_SAFE(&s_mux);
        if (l)
            vSemaphoreDelete(l);
    }
    if (!s_lock)
        return false;
    xSemaphoreTakeRecursive(s_lock, portMAX_DELAY);
    return true;
}

static void unlock(bool held)
{
    if (held)
        xSemaphoreGiveRecursive(s_lock);
}

esp_err_t __real_sdmmc_host_init(void);
esp_err_t __wrap_sdmmc_host_init(void)
{
    bool held = lock();
    esp_err_t e = __real_sdmmc_host_init();
    unlock(held);
    return e == ESP_ERR_INVALID_STATE ? ESP_OK : e;   /* already running for the other slot */
}

esp_err_t __wrap_sdmmc_host_deinit(void)
{
    ESP_LOGW(TAG, "sdmmc_host_deinit() ignored: the controller also serves the %s",
             s_coproc >= 0 ? "Wi-Fi coprocessor and the microSD card" : "microSD card");
    return ESP_OK;
}

#define LOCKED(name, params, args)            \
    esp_err_t __real_##name params;           \
    esp_err_t __wrap_##name params            \
    {                                         \
        bool held = lock();                   \
        esp_err_t r = __real_##name args;     \
        unlock(held);                         \
        return r;                             \
    }

LOCKED(sdmmc_host_init_slot, (int slot, const sdmmc_slot_config_t *config), (slot, config))
LOCKED(sdmmc_card_init, (const sdmmc_host_t *host, sdmmc_card_t *card), (host, card))
LOCKED(sdmmc_get_status, (sdmmc_card_t *card), (card))
LOCKED(sdmmc_read_sectors, (sdmmc_card_t *card, void *dst, size_t start, size_t count), (card, dst, start, count))
LOCKED(sdmmc_write_sectors, (sdmmc_card_t *card, const void *src, size_t start, size_t count),
       (card, src, start, count))
LOCKED(sdmmc_erase_sectors, (sdmmc_card_t *card, size_t start, size_t count, sdmmc_erase_arg_t arg),
       (card, start, count, arg))
LOCKED(sdmmc_io_read_byte, (sdmmc_card_t *card, uint32_t fn, uint32_t reg, uint8_t *out), (card, fn, reg, out))
LOCKED(sdmmc_io_write_byte, (sdmmc_card_t *card, uint32_t fn, uint32_t reg, uint8_t in, uint8_t *out),
       (card, fn, reg, in, out))
LOCKED(sdmmc_io_read_bytes, (sdmmc_card_t *card, uint32_t fn, uint32_t addr, void *dst, size_t size),
       (card, fn, addr, dst, size))
LOCKED(sdmmc_io_write_bytes, (sdmmc_card_t *card, uint32_t fn, uint32_t addr, const void *src, size_t size),
       (card, fn, addr, src, size))
LOCKED(sdmmc_io_read_blocks, (sdmmc_card_t *card, uint32_t fn, uint32_t addr, void *dst, size_t size),
       (card, fn, addr, dst, size))
LOCKED(sdmmc_io_write_blocks, (sdmmc_card_t *card, uint32_t fn, uint32_t addr, const void *src, size_t size),
       (card, fn, addr, src, size))
LOCKED(sdmmc_io_get_cis_data, (sdmmc_card_t *card, uint8_t *out, size_t size, size_t *inout),
       (card, out, size, inout))

/* esp_hosted's SDIO card initialisation, called from its "sdio_read" task */
int __real_hosted_sdio_card_init(void *ctx);
int __wrap_hosted_sdio_card_init(void *ctx)
{
    int r = __real_hosted_sdio_card_init(ctx);
    if (r == ESP_OK) {
        s_coproc = 1;
        return r;
    }
    s_coproc = -1;
    ESP_LOGE(TAG, "the Wi-Fi coprocessor does not answer on SDIO: no Wi-Fi until the next start");
    vTaskDelete(NULL);   /* instead of returning from the task function */
    return r;
}

int wifi_link_coprocessor(void) { return s_coproc; }
