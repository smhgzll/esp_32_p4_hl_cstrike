#include "modules_esp32.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include <string.h>

/* Written by pack_modules.py. The build ID is a hash of the modules, compiled into the firmware too:
   modules and firmware share structure layouts and an import table, so only a matching pair may run. */
typedef struct {
    char magic[8];
    uint32_t count, id;
    struct { char name[24]; uint32_t offset, size, crc; } entry[];
} module_image;

static const char *const TAG = "modules";

static const module_image *map_image(size_t *size)
{
    static const module_image *image;
    static size_t mapped;
    if (!image) {
        const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x40, "modules");
        esp_partition_mmap_handle_t handle;
        const void *data;
        if (!part || esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &data, &handle) != ESP_OK) {
            ESP_LOGE(TAG, "The modules partition is missing or cannot be mapped");
            return NULL;
        }
        const module_image *found = data;
        if (memcmp(found->magic, "LSHLMOD1", 8) || found->id != LAKESHARK_MODULES_ID) {
            ESP_LOGE(TAG, "The modules partition does not belong to this firmware: flash both");
            esp_partition_munmap(handle);
            return NULL;
        }
        image = found;
        mapped = part->size;
    }
    *size = mapped;
    return image;
}

bool xash_module_find(const char *name, const uint8_t **data, size_t *size)
{
    size_t limit;
    const module_image *image = map_image(&limit);
    if (!image) return false;
    for (uint32_t i = 0; i < image->count && i < 8; ++i) {
        if (strncmp(image->entry[i].name, name, sizeof(image->entry[i].name))) continue;
        const uint32_t offset = image->entry[i].offset, bytes = image->entry[i].size;
        if (offset > limit || bytes > limit - offset) return false;
        const uint8_t *start = (const uint8_t *)image + offset;
        if (esp_rom_crc32_le(0, start, bytes) != image->entry[i].crc) {
            ESP_LOGE(TAG, "%s is damaged: flash the modules partition again", name);
            return false;
        }
        *data = start;
        *size = bytes;
        return true;
    }
    return false;
}
