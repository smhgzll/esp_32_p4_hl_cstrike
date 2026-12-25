#include "waveshare_p4_sd.h"
#include "driver/sdmmc_host.h"
#include "diskio_impl.h"
#include "diskio_sdmmc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sd_pwr_ctrl.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include <string.h>

static sdmmc_card_t *card;

esp_err_t waveshare_p4_sd_mount(const char *base_path, int max_files)
{
    return waveshare_p4_sd_mount_at(base_path, max_files, SDMMC_FREQ_DEFAULT);
}

/* Sector cache behind FATFS, the least recently used sector makes room. (Mapped
   by sector number, folders pushed each other out: starting Half-Life's menu
   and joining a Counter-Strike server looks at 246 different folder sectors
   159,000 times, and 128 mapped slots still read 53,000 of them.)
   The buffers can be released at any time (low memory); the disk functions stay
   registered and read straight from the card while the buffers are gone.
   Tags store sector + 1; 0 is empty. */
enum { SECTOR_BYTES = 512, CACHE_RETRY_MISSES = 256 };
static SemaphoreHandle_t cache_lock;
static uint32_t *cache_tags, *cache_used;  // one allocation
static uint8_t *cache_data;
static unsigned cache_slots, cache_wanted, cache_misses, cache_last;
static uint32_t cache_uses;
static size_t cache_headroom;
static bool cache_allowed;  // the app says when allocating will not fragment its heap
static bool cache_kept;     // not released by the app's rule, only by low memory

static waveshare_p4_sd_counts_t counts;
waveshare_p4_sd_counts_t waveshare_p4_sd_counts(void) { return counts; }

static DSTATUS cached_initialize(unsigned char pdrv)
{
    (void)pdrv;
    return sdmmc_get_status(card) == ESP_OK ? 0 : STA_NOINIT;
}

static DSTATUS cached_status(unsigned char pdrv)
{
    (void)pdrv;
    return 0;  // as diskio_sdmmc with its status check disabled (the default)
}

static void cache_allocate(void)
{
    if (cache_slots || heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < cache_headroom) return;
    cache_tags = heap_caps_calloc(cache_wanted, 2 * sizeof(*cache_tags), MALLOC_CAP_SPIRAM);
    cache_data = heap_caps_malloc((size_t)cache_wanted * SECTOR_BYTES, MALLOC_CAP_SPIRAM);
    if (cache_tags && cache_data) {
        cache_used = cache_tags + cache_wanted;
        cache_slots = cache_wanted;
        return;
    }
    heap_caps_free(cache_tags);
    heap_caps_free(cache_data);
    cache_tags = NULL;
    cache_data = NULL;
}

static void cache_forget(uint32_t sector, unsigned count)
{
    for (unsigned i = 0; i < cache_slots; ++i)
        if (cache_tags[i] && cache_tags[i] - 1 - sector < count) cache_tags[i] = cache_used[i] = 0;
}

static bool cache_find(uint32_t sector)
{
    if (cache_last < cache_slots && cache_tags[cache_last] == sector + 1) return true;
    for (unsigned i = 0; i < cache_slots; ++i)
        if (cache_tags[i] == sector + 1) {
            cache_last = i;
            return true;
        }
    return false;
}

static void cache_store(uint32_t sector, const unsigned char *data)
{
    unsigned oldest = 0;
    for (unsigned i = 1; i < cache_slots; ++i)
        if (cache_used[i] < cache_used[oldest]) oldest = i;
    memcpy(cache_data + oldest * SECTOR_BYTES, data, SECTOR_BYTES);
    cache_tags[oldest] = sector + 1;
    cache_used[oldest] = ++cache_uses;
    cache_last = oldest;
}

static DRESULT cached_read(unsigned char pdrv, unsigned char *buff, uint32_t sector, unsigned count)
{
    (void)pdrv;
    xSemaphoreTake(cache_lock, portMAX_DELAY);
    if (!cache_slots && cache_allowed && ++cache_misses % CACHE_RETRY_MISSES == 0) cache_allocate();
    if (count == 1 && cache_slots && cache_find(sector)) {
        cache_used[cache_last] = ++cache_uses;
        memcpy(buff, cache_data + cache_last * SECTOR_BYTES, SECTOR_BYTES);
        ++counts.cached;
        xSemaphoreGive(cache_lock);
        return RES_OK;
    }
    const int64_t start = esp_timer_get_time();
    const bool ok = sdmmc_read_sectors(card, buff, sector, count) == ESP_OK;
    const int64_t taken = esp_timer_get_time() - start;
    ++counts.reads;
    counts.sectors += count;
    counts.read_us += taken;
    if (count == 1) ++counts.single, counts.single_us += taken;
    if (ok && count == 1 && cache_slots) cache_store(sector, buff);
    xSemaphoreGive(cache_lock);
    return ok ? RES_OK : RES_ERROR;
}

static DRESULT cached_write(unsigned char pdrv, const unsigned char *buff, uint32_t sector, unsigned count)
{
    (void)pdrv;
    xSemaphoreTake(cache_lock, portMAX_DELAY);
    cache_forget(sector, count);
#if CONFIG_WAVESHARE_P4_SD_SINGLE_SECTOR_WRITES
    bool ok = true;
    for (unsigned i = 0; ok && i < count; ++i)
        ok = sdmmc_write_sectors(card, buff + i * SECTOR_BYTES, sector + i, 1) == ESP_OK;
#else
    const bool ok = sdmmc_write_sectors(card, buff, sector, count) == ESP_OK;
#endif
    xSemaphoreGive(cache_lock);
    return ok ? RES_OK : RES_ERROR;
}

static DRESULT cached_ioctl(unsigned char pdrv, unsigned char cmd, void *buff)
{
    (void)pdrv;
    switch (cmd) {
    case CTRL_SYNC: return RES_OK;
    case GET_SECTOR_COUNT: *(DWORD *)buff = card->csd.capacity; return RES_OK;
    case GET_SECTOR_SIZE: *(WORD *)buff = card->csd.sector_size; return RES_OK;
#if FF_USE_TRIM
    case CTRL_TRIM: {
        if (sdmmc_can_trim(card) != ESP_OK) return RES_PARERR;
        const DWORD first = ((DWORD *)buff)[0], last = ((DWORD *)buff)[1];
        xSemaphoreTake(cache_lock, portMAX_DELAY);
        cache_forget(first, last - first + 1);
        const sdmmc_erase_arg_t arg = sdmmc_can_discard(card) == ESP_OK ? SDMMC_DISCARD_ARG : SDMMC_ERASE_ARG;
        const bool ok = sdmmc_erase_sectors(card, first, last - first + 1, arg) == ESP_OK;
        xSemaphoreGive(cache_lock);
        return ok ? RES_OK : RES_ERROR;
    }
#endif
    }
    return RES_ERROR;
}

esp_err_t waveshare_p4_sd_cache_sectors(unsigned slots, size_t headroom, bool keep)
{
    if (!card || card->csd.sector_size != SECTOR_BYTES) return ESP_ERR_INVALID_STATE;
    if (!slots) return ESP_ERR_INVALID_ARG;
    if (cache_lock) return ESP_OK;
    const BYTE pdrv = ff_diskio_get_pdrv_card(card);
    if (pdrv == 0xff) return ESP_ERR_NOT_FOUND;
    cache_lock = xSemaphoreCreateMutex();
    if (!cache_lock) return ESP_ERR_NO_MEM;
    cache_wanted = slots;
    cache_headroom = headroom;
    cache_kept = keep;
    if (keep) cache_allocate();
    static const ff_diskio_impl_t cached = {
        .init = cached_initialize, .status = cached_status, .read = cached_read,
        .write = cached_write, .ioctl = cached_ioctl,
    };
    ff_diskio_register(pdrv, &cached);
    ESP_LOGI("waveshare_p4_sd", "sector cache %u x %d bytes%s", slots, SECTOR_BYTES, keep ? "" : " when allowed");
    return ESP_OK;
}

size_t waveshare_p4_sd_cache_release(void)
{
    if (!cache_lock) return 0;
    xSemaphoreTake(cache_lock, portMAX_DELAY);
    const size_t released = cache_slots ? (size_t)cache_slots * (SECTOR_BYTES + 2 * sizeof(*cache_tags)) : 0;
    heap_caps_free(cache_tags);
    heap_caps_free(cache_data);
    cache_tags = cache_used = NULL;
    cache_data = NULL;
    cache_slots = 0;
    cache_misses = 0;
    xSemaphoreGive(cache_lock);
    return released;
}

esp_err_t waveshare_p4_sd_mount_at(const char *base_path, int max_files, int max_freq_khz)
{
    static char mounted_path[ESP_VFS_PATH_MAX + 1];
    if (!base_path || base_path[0] != '/' || strlen(base_path) >= sizeof(mounted_path) || max_files < 1 ||
        max_freq_khz < SDMMC_FREQ_PROBING)
        return ESP_ERR_INVALID_ARG;
    if (card) return strcmp(mounted_path, base_path) == 0 ? ESP_OK : ESP_ERR_INVALID_STATE;
    const sd_pwr_ctrl_ldo_config_t power_cfg = { .ldo_chan_id = 4 };
    sd_pwr_ctrl_handle_t power;
    esp_err_t result = sd_pwr_ctrl_new_on_chip_ldo(&power_cfg, &power);
    if (result != ESP_OK) return result;
    result = sd_pwr_ctrl_set_io_voltage(power, 3300);
    if (result != ESP_OK) {
        sd_pwr_ctrl_del_on_chip_ldo(power);
        return result;
    }
    // Let the switched SD supply settle before the host sends its first command.
    vTaskDelay(pdMS_TO_TICKS(200));

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.max_freq_khz = max_freq_khz;
    host.pwr_ctrl_handle = power;
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    const esp_vfs_fat_sdmmc_mount_config_t fat = {
        .format_if_mount_failed = false,
        .max_files = max_files,
    };
    sdmmc_card_t *mounted;
    result = esp_vfs_fat_sdmmc_mount(base_path, &host, &slot, &fat, &mounted);
    if (result != ESP_OK) {
        ESP_LOGW("waveshare_p4_sd", "SD mount failed: %s", esp_err_to_name(result));
        sd_pwr_ctrl_del_on_chip_ldo(power);
    } else {
        card = mounted;
        strcpy(mounted_path, base_path);
        ESP_LOGI("waveshare_p4_sd", "microSD mounted at %s, %d kHz", mounted_path, card->real_freq_khz);
    }
    return result;
}

void waveshare_p4_sd_cache_allow(bool allowed)
{
    if (!cache_lock || allowed == cache_allowed) return;
    cache_allowed = allowed;
    if (allowed) return;
    if (!cache_kept) {
        waveshare_p4_sd_cache_release();
        return;
    }
    // Low memory may have taken it from the last level, and the next one is about to be read.
    xSemaphoreTake(cache_lock, portMAX_DELAY);
    cache_allocate();
    xSemaphoreGive(cache_lock);
}
