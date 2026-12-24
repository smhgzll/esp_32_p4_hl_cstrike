/* Small blocks in PSRAM get an area of their own.

   Some are allocated in the middle of a game and stay for good: a client variable's name, a weapon's list of sprites,
   things of the game module. Between the big blocks of a map they split the memory for the next one: after a change of
   the map 17 MB were free, but no 2.5 MB in one piece.

   malloc, calloc and realloc of the whole firmware come here (--wrap in CMakeLists.txt). Internal RAM is used first,
   as in ESP-IDF's malloc. A full area overflows into the normal heap. free() needs nothing: ESP-IDF looks for the
   region of a block, newest region first. */
#include "xash_esp32.h"
#include "esp_heap_caps.h"
#include "esp_heap_caps_init.h"
#include "esp_log.h"
#include <string.h>

enum { SMALL_BLOCK = 2048, SMALL_AREA = 1024 * 1024 };  // a Counter-Strike game has 0.8 MB of such blocks
#define MALLOC_CAP_SMALL MALLOC_CAP_PID7                // means nothing on this chip

void *heap_caps_malloc_default(size_t size);  // malloc() and realloc() of ESP-IDF
void *heap_caps_realloc_default(void *memory, size_t size);
static bool ready;

void xash_small_blocks_init(void)
{
    const uint32_t caps[] = {MALLOC_CAP_SMALL, 0, 0};
    char *area = heap_caps_malloc(SMALL_AREA, MALLOC_CAP_SPIRAM);
    ready = area && heap_caps_add_region_with_caps(caps, (intptr_t)area, (intptr_t)area + SMALL_AREA) == ESP_OK;
    if (ready) return;
    ESP_LOGW("xash_memory", "No area for small blocks");
    heap_caps_free(area);
}

static void *small_block(size_t size)
{
    if (!ready || !size || size > SMALL_BLOCK) return NULL;
    void *memory = heap_caps_malloc(size, MALLOC_CAP_DEFAULT | MALLOC_CAP_INTERNAL);
    return memory ? memory : heap_caps_malloc(size, MALLOC_CAP_SMALL);
}

void *__wrap_malloc(size_t size)
{
    void *memory = small_block(size);
    return memory ? memory : heap_caps_malloc_default(size);
}

void *__wrap_calloc(size_t count, size_t size)
{
    size_t bytes;
    if (__builtin_mul_overflow(count, size, &bytes)) return NULL;
    void *memory = __wrap_malloc(bytes);
    return memory ? memset(memory, 0, bytes) : NULL;
}

void *__wrap_realloc(void *memory, size_t size)
{
    void *moved = memory ? small_block(size) : NULL;
    if (!moved) return heap_caps_realloc_default(memory, size);
    const size_t old = heap_caps_get_allocated_size(memory);
    memcpy(moved, memory, old < size ? old : size);
    heap_caps_free(memory);
    return moved;
}
