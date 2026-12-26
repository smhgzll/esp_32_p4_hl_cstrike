/* Stands in for ESP-IDF, FreeRTOS and the board's drivers so the LCD-7B firmware's own sources run on a PC.
   Heap sizes, allocation rules and the allocator are the board's; speed is not. See README.md. */
#define _GNU_SOURCE
#include "display.h"
#include "driver/uart.h"
#include "esp_elf.h"
#include "esp_heap_caps_init.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "tlsf.h"
#include "usb_input.h"
#include "waveshare_lcd7b.h"
#include "waveshare_p4_audio.h"
#include "waveshare_p4_sd.h"
#include "wifi_link.h"
#include <dirent.h>
#include <dlfcn.h>
#include <elf.h>
#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <link.h>
#include <pthread.h>
#include <stdarg.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

void *__real_malloc(size_t);
void *__real_calloc(size_t, size_t);
void *__real_realloc(void *, size_t);
void __real_free(void *);

static const char *setting(const char *name, const char *fallback)
{
    const char *value = getenv(name);
    return value && *value ? value : fallback;
}

int64_t esp_timer_get_time(void)
{
    static struct timespec start;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    if (!start.tv_sec) start = now;
    return (now.tv_sec - start.tv_sec) * 1000000LL + (now.tv_nsec - start.tv_nsec) / 1000;
}

void sim_log(char level, const char *tag, const char *format, ...)
{
    char line[1024];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    printf("%c (%u) %s: %s\n", level, (unsigned)(esp_timer_get_time() / 1000), tag, line);
}

const char *esp_err_to_name(esp_err_t error)
{
    static __thread char text[24];
    snprintf(text, sizeof(text), error ? "error 0x%x" : "ESP_OK", error);
    return text;
}

/* ---- The two heaps. ESP-IDF uses this TLSF allocator too, so fragmentation is comparable. */

typedef struct { tlsf_t tlsf; char *base; size_t size, free, low; } heap;
static heap psram, sram;
static heap region;  // heap_caps_add_region_with_caps(): one, inside the PSRAM heap
static uint32_t region_caps;
static heap dma;  // CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL: used last, but malloc takes from it too, as on the board
static size_t small[8];  // bytes in live blocks of up to 64, 128, ... 8192 bytes 
static pthread_mutex_t heap_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned failures;

static size_t *size_class(size_t size)
{
    int i = 0;
    while (i < 7 && size > 64u << i) ++i;
    return &small[i];
}

static void heap_open(heap *h, size_t size)
{
    h->base = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (h->base == MAP_FAILED) abort();
    h->tlsf = tlsf_create_with_pool(h->base, size, size);
    h->size = size;
    h->free = h->low = size - tlsf_size(h->tlsf);
}

/* SIM_BLOCKS=<bytes>: when about that many bytes are requested, and at each !heap, shots/blocks<n>.txt gets every block
   of the PSRAM heap and of the area for small blocks, with the functions that allocated it. */
enum { TRACED = 1 << 20, TRACE_DEPTH = 9 };
static struct trace { void *block, *from[TRACE_DEPTH]; } *traces;
static size_t trace_size;

/* The board's memory after the firmware image: PSRAM less code, constants and .bss; internal RAM as reported
   by the link. build.py passes the numbers of the firmware build. */
__attribute__((constructor(101))) static void heaps_open(void)
{
    heap_open(&psram, atoi(setting("SIM_PSRAM", "0")) ?: SIM_PSRAM_BYTES);
    heap_open(&sram, SIM_SRAM_BYTES - SIM_RESERVE);
    heap_open(&dma, SIM_RESERVE);
    trace_size = atoi(setting("SIM_BLOCKS", "0"));
    if (trace_size) traces = mmap(NULL, TRACED * sizeof(*traces), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
}

static heap *owner(const void *p)
{
    const char *c = p;
    if (region.base && c >= region.base && c < region.base + region.size) return &region;
    if (c >= psram.base && c < psram.base + psram.size) return &psram;
    if (c >= dma.base && c < dma.base + dma.size) return &dma;
    return c >= sram.base && c < sram.base + sram.size ? &sram : NULL;
}

static void *heap_take(heap *h, size_t align, size_t size)
{
    void *p = align > 4 ? tlsf_memalign(h->tlsf, align, size) : tlsf_malloc(h->tlsf, size);
    if (!p) return NULL;
    h->free -= tlsf_block_size(p) + tlsf_alloc_overhead();
    if (h->free < h->low) h->low = h->free;
    return p;
}

static struct trace *trace_of(void *p, bool add)
{
    for (unsigned i = (uintptr_t)p / 4 * 2654435761u >> 12;; i = (i + 1) % TRACED)
        if (traces[i].block == p || (add && !traces[i].block)) return &traces[i];
        else if (!traces[i].block) return NULL;
}

static bool write_block(void *p, size_t size, int used, void *out)
{
    const struct trace *t = used ? trace_of(p, false) : NULL;
    fprintf(out, "%zu %zu %s", (size_t)((char *)p - psram.base), size, used ? "used" : "free");
    for (int i = 0; t && i < TRACE_DEPTH && t->from[i]; ++i) fprintf(out, " %p", t->from[i]);
    fputc('\n', out);
    return true;
}

static void trace_request(size_t size)
{
    static int count;
    char name[256];
    if (size && (size < trace_size || size > trace_size + trace_size / 50)) return;
    snprintf(name, sizeof(name), "%s/blocks%d.txt", setting("SIM_SHOTS", "."), ++count);
    FILE *out = fopen(name, "w");
    pthread_mutex_lock(&heap_lock);
    if (out) tlsf_walk_pool(tlsf_get_pool(psram.tlsf), write_block, out);
    if (out && region.base) tlsf_walk_pool(tlsf_get_pool(region.tlsf), write_block, out);
    pthread_mutex_unlock(&heap_lock);
    if (out) fclose(out);
}

static void *take(size_t align, size_t size, uint32_t caps)
{
    if (!size) return NULL;
    void *from[TRACE_DEPTH + 2] = {0};
    if (traces) backtrace(from, TRACE_DEPTH + 2), trace_request(size);
    heap *first = &sram, *second = &dma, *third = NULL;
    const bool probe = caps & region_caps || (caps & MALLOC_CAP_DEFAULT && caps & MALLOC_CAP_INTERNAL);
    if (caps & region_caps) first = &region, second = NULL;
    else if (caps & MALLOC_CAP_SPIRAM) first = &psram, second = NULL;
    else if (!(caps & (MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA))) {
        if (size > SIM_ALWAYS_INTERNAL) first = &psram, second = &sram, third = &dma;
        else third = &psram;
    }
    pthread_mutex_lock(&heap_lock);
    void *p = heap_take(first, align, size);
    if (!p && second) p = heap_take(second, align, size);
    if (!p && third) p = heap_take(third, align, size);
    if (!p) failures += !probe;
    else *size_class(tlsf_block_size(p)) += tlsf_block_size(p);
    if (p && traces) {
        struct trace *t = trace_of(p, true);
        t->block = p;
        memcpy(t->from, from + 2, sizeof(t->from));
    }
    const unsigned failed = p || probe ? 0 : failures;
    pthread_mutex_unlock(&heap_lock);
    if (failed && failed <= 20 && size > 256 * 1024) {  // addr2line -e xash-sim tells where it came from
        void *frames[14];
        backtrace_symbols_fd(frames, backtrace(frames, 14), 2);
    }
    if (failed && failed <= 20)
        fprintf(stderr, "[sim] no memory: %zu bytes, %s\n", size, caps & MALLOC_CAP_SPIRAM ? "PSRAM" : third ? "any" : "internal");
    return p;
}

void *heap_caps_malloc(size_t size, uint32_t caps) { return take(0, size, caps); }
void *heap_caps_aligned_alloc(size_t align, size_t size, uint32_t caps) { return take(align, size, caps); }
void *heap_caps_calloc(size_t count, size_t size, uint32_t caps)
{
    void *p = take(0, count * size, caps);
    return p ? memset(p, 0, count * size) : NULL;
}

void heap_caps_free(void *p)
{
    heap *h = owner(p);
    if (!p) return;
    if (!h) { __real_free(p); return; }
    pthread_mutex_lock(&heap_lock);
    h->free += tlsf_block_size(p) + tlsf_alloc_overhead();
    *size_class(tlsf_block_size(p)) -= tlsf_block_size(p);
    tlsf_free(h->tlsf, p);
    pthread_mutex_unlock(&heap_lock);
}

void *heap_caps_realloc(void *p, size_t size, uint32_t caps)
{
    heap *h = owner(p);
    if (!p) return take(0, size, caps);
    if (!size) { heap_caps_free(p); return NULL; }
    if (!h) return __real_realloc(p, size);
    pthread_mutex_lock(&heap_lock);
    const size_t before = tlsf_block_size(p);
    void *grown = h == &region ? NULL : tlsf_realloc(h->tlsf, p, size);  // its capabilities don't match
    if (grown) {
        *size_class(before) -= before;
        *size_class(tlsf_block_size(grown)) += tlsf_block_size(grown);
        h->free += before - tlsf_block_size(grown);
        if (h->free < h->low) h->low = h->free;
    }
    pthread_mutex_unlock(&heap_lock);
    if (grown) return grown;
    grown = take(0, size, caps);
    if (!grown) return NULL;
    memcpy(grown, p, before < size ? before : size);
    heap_caps_free(p);
    return grown;
}

size_t heap_caps_get_allocated_size(void *p) { return tlsf_block_size(p); }

esp_err_t heap_caps_add_region_with_caps(const uint32_t caps[], intptr_t start, intptr_t end)
{
    if (region.base) return ESP_FAIL;
    region.base = (char *)start, region.size = end - start;
    region.tlsf = tlsf_create_with_pool(region.base, region.size, region.size);
    region.free = region.low = region.size - tlsf_size(region.tlsf);
    region_caps = caps[0];
    return ESP_OK;
}

static bool largest_block(void *p, size_t size, int used, void *out)
{
    (void)p;
    if (!used && size > *(size_t *)out) *(size_t *)out = size;
    return true;
}

static heap *which(uint32_t caps) { return caps & MALLOC_CAP_SPIRAM ? &psram : &sram; }
static size_t reserved(uint32_t caps, size_t bytes) { return caps & MALLOC_CAP_SPIRAM ? 0 : bytes; }
size_t heap_caps_get_free_size(uint32_t caps) { return which(caps)->free + reserved(caps, dma.free); }
size_t heap_caps_get_minimum_free_size(uint32_t caps) { return which(caps)->low + reserved(caps, dma.low); }
size_t heap_caps_get_total_size(uint32_t caps) { return which(caps)->size + reserved(caps, dma.size); }
size_t heap_caps_get_largest_free_block(uint32_t caps)
{
    size_t largest = 0;
    pthread_mutex_lock(&heap_lock);
    tlsf_walk_pool(tlsf_get_pool(which(caps)->tlsf), largest_block, &largest);
    pthread_mutex_unlock(&heap_lock);
    return largest;
}
bool esp_ptr_internal(const void *p) { return owner(p) != &psram; }

void *heap_caps_malloc_default(size_t size) { return take(0, size, MALLOC_CAP_DEFAULT); }  // small_blocks.c has malloc
void *heap_caps_realloc_default(void *p, size_t size) { return heap_caps_realloc(p, size, MALLOC_CAP_DEFAULT); }
void __wrap_free(void *p) { heap_caps_free(p); }

/* ---- The card's FAT file system does not distinguish case. */

static const char *on_card(const char *path, char out[1024])
{
    struct stat info;
    int __real_stat(const char *, struct stat *);
    if (strncmp(path, "/sdcard/", 8) || strlen(path) >= 1024 || !__real_stat(path, &info)) return path;
    strcpy(out, path);
    for (char *part = out + 8; *part;) {
        char *end = strchrnul(part, '/'), after = *end;
        *end = 0;
        if (*part && __real_stat(out, &info)) {
            part[-1] = 0;
            DIR *__real_opendir(const char *);
            DIR *dir = __real_opendir(part - 8 == out ? "/sdcard" : out);
            part[-1] = '/';
            bool found = false;
            for (struct dirent *entry; dir && !found && (entry = readdir(dir));)
                if (!strcasecmp(entry->d_name, part)) strcpy(part, entry->d_name), found = true;
            if (dir) closedir(dir);
            if (!found) { *end = after; return out; }
        }
        *end = after;
        part = after ? end + 1 : end;
    }
    return out;
}
#define ON_CARD(type, name, args, call) type __real_##name args; type __wrap_##name args { char real[1024]; return __real_##name call; }
ON_CARD(FILE *, fopen, (const char *path, const char *mode), (on_card(path, real), mode))
ON_CARD(DIR *, opendir, (const char *path), (on_card(path, real)))
ON_CARD(int, stat, (const char *path, struct stat *info), (on_card(path, real), info))
ON_CARD(int, remove, (const char *path), (on_card(path, real)))
int __real_open(const char *path, int flags, ...);
int __wrap_open(const char *path, int flags, int mode) { char real[1024]; return __real_open(on_card(path, real), flags, mode); }

/* ---- Tasks and semaphores */

struct sim_sem { pthread_mutex_t lock; pthread_cond_t change; int count, max, depth; bool recursive; pthread_t owner; };
struct sim_task { pthread_t thread; struct sim_sem *notify; TaskFunction_t code; void *context, *stack; };
static __thread struct sim_task *current;
void *volatile pxCurrentTCBs[2];

SemaphoreHandle_t sim_sem_create(int count, int max, bool recursive)
{
    struct sim_sem *s = heap_caps_calloc(1, sizeof(*s), MALLOC_CAP_INTERNAL);
    if (!s) return NULL;
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_mutex_init(&s->lock, NULL);
    pthread_cond_init(&s->change, &attr);
    s->count = count, s->max = max, s->recursive = recursive;
    return s;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t ticks)
{
    struct timespec until;
    clock_gettime(CLOCK_MONOTONIC, &until);
    until.tv_sec += ticks / 1000;
    if ((until.tv_nsec += ticks % 1000 * 1000000L) >= 1000000000L) until.tv_nsec -= 1000000000L, ++until.tv_sec;
    pthread_mutex_lock(&s->lock);
    if (s->recursive && s->depth && pthread_equal(s->owner, pthread_self())) {
        ++s->depth;
        pthread_mutex_unlock(&s->lock);
        return pdTRUE;
    }
    int error = 0;
    while (!s->count && !error)
        error = ticks == portMAX_DELAY ? pthread_cond_wait(&s->change, &s->lock)
                                       : pthread_cond_timedwait(&s->change, &s->lock, &until);
    const bool taken = s->count > 0;
    if (taken) --s->count, s->depth = 1, s->owner = pthread_self();
    pthread_mutex_unlock(&s->lock);
    return taken;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t s)
{
    pthread_mutex_lock(&s->lock);
    const bool nested = s->recursive && --s->depth > 0;
    const bool given = nested || s->count < s->max;
    if (!nested && given) ++s->count;
    pthread_cond_signal(&s->change);
    pthread_mutex_unlock(&s->lock);
    return given;
}

void vSemaphoreDelete(SemaphoreHandle_t s) { heap_caps_free(s); }

static void *task_main(void *context)
{
    current = context;
    current->code(current->context);
    return NULL;
}

BaseType_t xTaskCreatePinnedToCoreWithCaps(TaskFunction_t code, const char *name, uint32_t stack, void *context,
                                           UBaseType_t priority, TaskHandle_t *task, BaseType_t core, uint32_t caps)
{
    (void)name, (void)priority, (void)core;
    // The thread runs on its own large stack; the board's stack is only taken from the heap.
    void *memory = heap_caps_malloc(stack, caps);
    struct sim_task *t = __real_calloc(1, sizeof(*t));
    if (!memory) { __real_free(t); return pdFALSE; }
    t->stack = memory, t->code = code, t->context = context, t->notify = sim_sem_create(0, 1 << 20, false);
    if (task) *task = t;
    pthread_create(&t->thread, NULL, task_main, t);
    pthread_detach(t->thread);
    return pdPASS;
}

BaseType_t xTaskCreatePinnedToCore(TaskFunction_t code, const char *name, uint32_t stack, void *context,
                                   UBaseType_t priority, TaskHandle_t *task, BaseType_t core)
{
    return xTaskCreatePinnedToCoreWithCaps(code, name, stack, context, priority, task, core, MALLOC_CAP_INTERNAL);
}

void vTaskDelete(TaskHandle_t t)
{
    const bool self = !t || t == current;
    if (!t) t = current;
    if (!self) pthread_cancel(t->thread);
    heap_caps_free(t->stack);
    t->stack = NULL;
    if (self) pthread_exit(NULL);
}
void vTaskDeleteWithCaps(TaskHandle_t t) { vTaskDelete(t); }

void vTaskDelay(TickType_t ticks)
{
    if (ticks == portMAX_DELAY) for (;;) pause();
    usleep(ticks * 1000);
}

TaskHandle_t xTaskGetCurrentTaskHandle(void) { return current; }
TaskHandle_t xTaskGetIdleTaskHandleForCore(BaseType_t core) { (void)core; return NULL; }
uint32_t ulTaskGetIdleRunTimeCounterForCore(BaseType_t core) { (void)core; return 0; }
void vPortExitCriticalMultiCore(void *lock) { (void)lock; }
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks) { (void)clear; return xSemaphoreTake(current->notify, ticks); }
BaseType_t xTaskNotifyGive(TaskHandle_t t) { return xSemaphoreGive(t->notify); }

/* The game thread's stack is painted; x86 frames are close to, not the same as, the board's. */
enum { SIM_STACK = 1024 * 1024 };
static unsigned char *main_stack;
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t t)
{
    (void)t;
    size_t unused = 0;
    while (unused < SIM_STACK && main_stack[unused] == 0xa5) ++unused;
    const size_t used = SIM_STACK - unused;
    return used < SIM_MAIN_STACK ? SIM_MAIN_STACK - used : 0;
}

/* ---- Restart, settings, flash */

static void heap_report(const char *when)
{
    fflush(stdout);
    printf("[sim] %s: PSRAM free %zu KB, lowest %zu KB, largest block %zu KB; SRAM free %zu KB, lowest %zu KB, "
           "reserve %zu KB; small area %zu KB, lowest %zu KB; failed allocations %u; main stack left %u B\n", when, psram.free / 1024, psram.low / 1024,
           heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024, sram.free / 1024, sram.low / 1024, dma.free / 1024,
           region.free / 1024, region.low / 1024,
           failures, uxTaskGetStackHighWaterMark(NULL));
    printf("[sim] %s: KB in malloc blocks up to", when);
    for (int i = 0; i < 8; ++i) printf(i < 7 ? " %d:%zu" : " more:%zu", 64 << i, small[i] / 1024);
    printf("\n");
    fflush(stdout);
}

void esp_restart(void)
{
    heap_report("restart");
    _exit(0);
}

esp_err_t nvs_open(const char *space, int mode, nvs_handle_t *out) { (void)space, (void)mode; *out = 1; return ESP_OK; }
static void nvs_path(char *out, size_t size, const char *key) { snprintf(out, size, "%s/%s", setting("SIM_NVS", "."), key); }
esp_err_t nvs_get_str(nvs_handle_t store, const char *key, char *out, size_t *length)
{
    (void)store;
    char path[256];
    nvs_path(path, sizeof(path), key);
    FILE *file = fopen(path, "r");
    if (!file) return ESP_ERR_NOT_FOUND;
    const size_t bytes = fread(out, 1, *length - 1, file);
    out[bytes] = 0;
    *length = bytes + 1;
    fclose(file);
    return ESP_OK;
}
esp_err_t nvs_set_str(nvs_handle_t store, const char *key, const char *value)
{
    (void)store;
    char path[256];
    nvs_path(path, sizeof(path), key);
    FILE *file = fopen(path, "w");
    if (!file) return ESP_FAIL;
    fputs(value, file);
    fclose(file);
    return ESP_OK;
}

static const uint8_t *modules_image;
const esp_partition_t *esp_partition_find_first(int type, int subtype, const char *label)
{
    static esp_partition_t part;
    (void)type, (void)subtype;
    if (!label || strcmp(label, "modules")) return NULL;
    const int fd = open(setting("SIM_MODULES", "modules.bin"), O_RDONLY);
    struct stat info;
    if (fd < 0 || fstat(fd, &info)) return NULL;
    part.size = info.st_size;
    modules_image = mmap(NULL, part.size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    return modules_image == MAP_FAILED ? NULL : &part;
}
esp_err_t esp_partition_mmap(const esp_partition_t *part, size_t offset, size_t size, int memory, const void **out,
                             esp_partition_mmap_handle_t *handle)
{
    (void)part, (void)size, (void)memory;
    *out = modules_image + offset;
    *handle = 1;
    return ESP_OK;
}

uint32_t esp_rom_crc32_le(uint32_t crc, const uint8_t *data, uint32_t size)
{
    crc = ~crc;
    while (size--) {
        crc ^= *data++;
        for (int i = 0; i < 8; ++i) crc = crc >> 1 ^ (crc & 1 ? 0xedb88320 : 0);
    }
    return ~crc;
}

/* ---- Game modules: check and measure the board's RV32 file, then run the PC build of the same source. */

int esp_elf_init(esp_elf_t *elf) { memset(elf, 0, sizeof(*elf)); return 0; }

int esp_elf_relocate(esp_elf_t *elf, const uint8_t *payload, size_t size)
{
    const Elf32_Ehdr *header = (const Elf32_Ehdr *)payload;
    if (size < sizeof(*header) || memcmp(header->e_ident, ELFMAG, SELFMAG) || header->e_machine != EM_RISCV) return -1;
    const Elf32_Phdr *program = (const Elf32_Phdr *)(payload + header->e_phoff);
    uint32_t low = ~0u, high = 0;
    for (int i = 0; i < header->e_phnum; ++i) {
        if (program[i].p_type != PT_LOAD) continue;
        if (program[i].p_vaddr < low) low = program[i].p_vaddr;
        if (program[i].p_vaddr + program[i].p_memsz > high) high = program[i].p_vaddr + program[i].p_memsz;
    }
    elf->segment_size = high - low;
    elf->psegment = heap_caps_malloc(elf->segment_size, MALLOC_CAP_SPIRAM);  // what the board needs for it
    if (!elf->psegment) return -1;

    struct { char magic[8]; uint32_t count, id; struct { char name[24]; uint32_t offset, size, crc; } entry[8]; } const
        *image = (const void *)modules_image;
    char path[512] = "";
    for (uint32_t i = 0; i < image->count && i < 8; ++i)
        if (modules_image + image->entry[i].offset == payload)
            snprintf(path, sizeof(path), "%s/%s.so", setting("SIM_MODULES_PC", "."), image->entry[i].name);
    elf->library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!elf->library) { sim_log('E', "sim", "%s", dlerror()); return -1; }

    struct link_map *map;
    const Elf32_Sym *symbols = NULL;
    const char *strings = NULL;
    const uint32_t *hash = NULL;
    dlinfo(elf->library, RTLD_DI_LINKMAP, &map);
    for (const ElfW(Dyn) *d = map->l_ld; d->d_tag != DT_NULL; ++d) {
        if (d->d_tag == DT_SYMTAB) symbols = (const void *)d->d_un.d_ptr;
        if (d->d_tag == DT_STRTAB) strings = (const void *)d->d_un.d_ptr;
        if (d->d_tag == DT_HASH) hash = (const void *)d->d_un.d_ptr;
    }
    elf->symtab = __real_calloc(hash[1], sizeof(*elf->symtab));
    for (uint32_t i = 0; i < hash[1]; ++i)
        if (symbols[i].st_shndx != SHN_UNDEF)
            elf->symtab[elf->num++] = (sim_symbol){strings + symbols[i].st_name, (void *)(map->l_addr + symbols[i].st_value)};
    return 0;
}

int esp_elf_request(esp_elf_t *elf, int option, int argc, char *argv[]) { (void)elf, (void)option, (void)argc, (void)argv; return 0; }
void esp_elf_deinit(esp_elf_t *elf)
{
    heap_caps_free(elf->psegment);
    __real_free(elf->symtab);
    if (elf->library) dlclose(elf->library);
    memset(elf, 0, sizeof(*elf));
}

/* ---- Panel, card, speaker, Wi-Fi */

int game_width = LAKESHARK_RENDER_WIDTH, game_height = LAKESHARK_RENDER_HEIGHT;
static uint16_t *draw[2];
static int drawing;
static unsigned frames;
static char shot[256];
static pthread_mutex_t shot_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t shot_done = PTHREAD_COND_INITIALIZER;

esp_err_t game_display_init(void)
{
    if (draw[0]) return ESP_OK;
    // Two scanout buffers of the panel, as in common/display.c.
    for (int i = 0; i < 2; ++i)
        if (!heap_caps_aligned_alloc(128, LCD7B_WIDTH * LCD7B_HEIGHT * 2, MALLOC_CAP_SPIRAM)) return ESP_ERR_NO_MEM;
    for (int i = 0; i < 2; ++i)
        if (!(draw[i] = heap_caps_aligned_alloc(128, GAME_WIDTH * GAME_HEIGHT * 2, MALLOC_CAP_SPIRAM))) return ESP_ERR_NO_MEM;
    return ESP_OK;
}
esp_err_t game_display_set_size(int width, int height)
{
    if (draw[0]) {
        uint16_t *next[2];
        for (int i = 0; i < 2; ++i) next[i] = heap_caps_aligned_alloc(128, width * height * 2, MALLOC_CAP_SPIRAM);
        for (int i = 0; i < 2; ++i) heap_caps_free(next[0] && next[1] ? draw[i] : next[i]);
        if (!next[0] || !next[1]) return ESP_ERR_NO_MEM;
        memcpy(draw, next, sizeof(draw));
    }
    game_width = width;
    game_height = height;
    return ESP_OK;
}
uint16_t *game_display_buffer(void) { return draw[drawing]; }
uint16_t *game_display_exchange(uint16_t *frame)
{
    uint16_t *const free_frame = draw[drawing];
    draw[drawing] = frame;
    return free_frame;
}
esp_err_t game_display_present(void)
{
    const uint16_t *frame = draw[drawing];
    ++frames;
    pthread_mutex_lock(&shot_lock);
    if (shot[0]) {
        FILE *file = fopen(shot, "wb");
        if (file) {
            fprintf(file, "P6 %d %d 255\n", GAME_WIDTH, GAME_HEIGHT);
            for (int i = 0; i < GAME_WIDTH * GAME_HEIGHT; ++i) {
                const unsigned c = frame[i];
                const unsigned char rgb[3] = {(c >> 11) * 255 / 31, (c >> 5 & 63) * 255 / 63, (c & 31) * 255 / 31};
                fwrite(rgb, 1, 3, file);
            }
            fclose(file);
        }
        shot[0] = 0;
        pthread_cond_signal(&shot_done);
    }
    pthread_mutex_unlock(&shot_lock);
    drawing ^= 1;
    return ESP_OK;
}
esp_err_t game_display_wait_visible(void) { return ESP_OK; }
esp_err_t game_display_brightness(unsigned percent) { (void)percent; return ESP_OK; }
esp_err_t game_display_blank_for_restart(void) { return ESP_OK; }
unsigned game_display_scale_us(void) { return 0; }
void game_display_view(int *x, int *y, int *w, int *h) { *x = *y = 0; *w = LCD7B_WIDTH; *h = LCD7B_HEIGHT; }

esp_err_t lcd7b_sd_power_on(void) { return ESP_OK; }
esp_err_t waveshare_p4_sd_mount_at(const char *path, int files, int khz) { (void)path, (void)files, (void)khz; return ESP_OK; }
static void *sector_cache;
static size_t sector_bytes, sector_headroom;
static bool sector_kept;
static void sector_allocate(void)
{
    if (!sector_cache && psram.free > sector_headroom) sector_cache = heap_caps_malloc(sector_bytes, MALLOC_CAP_SPIRAM);
}
esp_err_t waveshare_p4_sd_cache_sectors(unsigned slots, size_t headroom, bool keep)
{
    sector_bytes = slots * 520;
    sector_headroom = headroom;
    sector_kept = keep;
    if (keep) sector_allocate();
    return ESP_OK;
}
waveshare_p4_sd_counts_t waveshare_p4_sd_counts(void) { return (waveshare_p4_sd_counts_t){0}; }
size_t waveshare_p4_sd_cache_release(void)
{
    const size_t bytes = sector_cache ? sector_bytes : 0;
    heap_caps_free(sector_cache);
    sector_cache = NULL;
    return bytes;
}
void waveshare_p4_sd_cache_allow(bool allowed)
{
    if (!allowed && !sector_kept) waveshare_p4_sd_cache_release();
    else sector_allocate();
}

struct waveshare_p4_audio { uint32_t rate; FILE *file; };
static struct waveshare_p4_audio speaker;
static int64_t audio_due;
static unsigned loud_blocks;
esp_err_t waveshare_p4_audio_open(waveshare_p4_audio **out, uint32_t rate, unsigned volume)
{
    (void)volume;
    speaker.rate = rate;
    if (*setting("SIM_AUDIO", "")) speaker.file = fopen(setting("SIM_AUDIO", ""), "wb");
    *out = &speaker;
    return ESP_OK;
}
esp_err_t waveshare_p4_audio_set_volume(waveshare_p4_audio *audio, unsigned volume) { (void)audio, (void)volume; return ESP_OK; }
esp_err_t waveshare_p4_audio_write(waveshare_p4_audio *audio, const int16_t *pcm, size_t count, size_t *written, uint32_t timeout)
{
    (void)timeout;
    const int64_t now = esp_timer_get_time();
    if (audio_due < now) audio_due = now;
    if (audio_due > now) usleep(audio_due - now);
    audio_due += count * 1000000LL / audio->rate;
    if (audio->file) fwrite(pcm, 4, count, audio->file);
    for (size_t i = 0; i < count * 2; ++i) if (abs(pcm[i]) > 300) { ++loud_blocks; break; }
    *written = count;
    return ESP_OK;
}
void waveshare_p4_audio_close(waveshare_p4_audio *audio) { if (audio && audio->file) fclose(audio->file), audio->file = NULL; }

/* Always connected when SIM_IP is set (tests in a network namespace). Otherwise a radio with three networks to
   try the menu with: the password of the secured ones is "password", and an answer takes a second. */
static char wifi_ssid[33];
static int wifi_reason;
static int64_t wifi_joined, wifi_scanned = -1;
esp_err_t wifi_link_start(const char *config) { (void)config; return ESP_OK; }
void wifi_link_get(wifi_link_status *status)
{
    memset(status, 0, sizeof(*status));
    const bool answered = esp_timer_get_time() - wifi_joined > 1000000;
    const char *address = setting("SIM_IP", wifi_ssid[0] && answered && !wifi_reason ? "192.168.1.20" : "");
    status->state = *address ? WIFI_LINK_CONNECTED : wifi_ssid[0] ? WIFI_LINK_CONNECTING : WIFI_LINK_IDLE;
    snprintf(status->ssid, sizeof(status->ssid), "%s", wifi_ssid[0] ? wifi_ssid : *address ? "simulator" : "");
    if (answered) status->reason = wifi_reason;
    if (!*address) return;
    snprintf(status->address, sizeof(status->address), "%s", address);
    unsigned a, b, c;
    if (sscanf(address, "%u.%u.%u", &a, &b, &c) == 3) status->broadcast = a | b << 8 | c << 16 | 255u << 24;
    status->rssi = -50;
}
esp_err_t wifi_link_join(const char *ssid, const char *password, bool save)
{
    (void)save;
    snprintf(wifi_ssid, sizeof(wifi_ssid), "%s", ssid);
    wifi_reason = !strcmp(ssid, "Cafe") || !strcmp(password, "password") ? 0 : 15;
    wifi_joined = esp_timer_get_time();
    return ESP_OK;
}
void wifi_link_leave(bool forget) { (void)forget; wifi_ssid[0] = 0; }
esp_err_t wifi_link_scan(void) { wifi_scanned = esp_timer_get_time(); return ESP_OK; }
int wifi_link_scan_results(wifi_link_network *out, int max)
{
    static const wifi_link_network list[] = {{"simulator", -48, true}, {"A longer network name", -67, true}, {"Cafe", -81, false}};
    if (wifi_scanned >= 0 && esp_timer_get_time() - wifi_scanned < 1000000) return -1;
    if (wifi_scanned < 0) return 0;
    const int count = max < 3 ? max : 3;
    memcpy(out, list, count * sizeof(*list));
    return count;
}
const char *wifi_link_state_name(wifi_link_state state)
{
    return state == WIFI_LINK_CONNECTED ? "connected" : state == WIFI_LINK_CONNECTING ? "connecting" : "idle";
}

/* ---- Input. Each stdin line is a line on the serial console; lines with ! drive the simulator itself. */

static pthread_mutex_t input_lock = PTHREAD_MUTEX_INITIALIZER;
static char serial[8192];
static int serial_length;
static usb_input_event events[256];
static unsigned event_in, event_out;
static int motion_x, motion_y, finger_x, finger_y;
static bool finger, finger_changed;
static bool devices = true;

esp_err_t uart_driver_install(int port, int rx, int tx, int size, void *queue, int flags)
{ (void)port, (void)rx, (void)tx, (void)size, (void)queue, (void)flags; return ESP_OK; }
int uart_write_bytes(int port, const void *data, size_t size) { (void)port, (void)data; return size; }
int uart_read_bytes(int port, void *data, uint32_t size, TickType_t ticks)
{
    (void)port, (void)ticks;
    pthread_mutex_lock(&input_lock);
    const int bytes = serial_length < (int)size ? serial_length : (int)size;
    memcpy(data, serial, bytes);
    memmove(serial, serial + bytes, serial_length -= bytes);
    pthread_mutex_unlock(&input_lock);
    return bytes;
}

static void send_event(usb_input_type type, int code, int value)
{
    pthread_mutex_lock(&input_lock);
    events[event_in++ % 256] = (usb_input_event){type, code, value, 0};
    pthread_mutex_unlock(&input_lock);
}
esp_err_t usb_input_start(int core) { (void)core; devices = !atoi(setting("SIM_NO_USB", "0")); return ESP_OK; }
bool usb_input_next(usb_input_event *event)
{
    pthread_mutex_lock(&input_lock);
    const bool any = event_out != event_in;
    if (any) *event = events[event_out++ % 256];
    pthread_mutex_unlock(&input_lock);
    return any;
}
bool usb_input_overflowed(void) { return false; }
void usb_input_motion(int *dx, int *dy)
{
    pthread_mutex_lock(&input_lock);
    *dx = motion_x, *dy = motion_y;
    motion_x = motion_y = 0;
    pthread_mutex_unlock(&input_lock);
}
bool usb_input_gamepad(HidGamepadState *state, uint8_t *axes) { (void)state, (void)axes; return false; }
void usb_input_counts(int *keyboards, int *mice, int *pads) { *keyboards = *mice = devices; *pads = 0; }
esp_err_t lcd7b_touch_init(void) { return ESP_OK; }
int lcd7b_touch_read(lcd7b_touch points[LCD7B_MAX_TOUCHES])
{
    pthread_mutex_lock(&input_lock);
    const int count = finger_changed || finger ? finger : -1;
    finger_changed = false;
    points[0] = (lcd7b_touch){finger_x, finger_y, 0};
    pthread_mutex_unlock(&input_lock);
    return count;
}

static void *console(void *unused)
{
    (void)unused;
    char line[1024], name[200];
    int a, b;
    while (fgets(line, sizeof(line), stdin)) {
        if (line[0] != '!') {
            pthread_mutex_lock(&input_lock);
            const int length = strlen(line);
            if (serial_length + length <= (int)sizeof(serial)) memcpy(serial + serial_length, line, length), serial_length += length;
            pthread_mutex_unlock(&input_lock);
        } else if (sscanf(line, "!wait %d", &a) == 1) usleep(a * 1000);
        else if (sscanf(line, "!shot %199s", name) == 1) {
            pthread_mutex_lock(&shot_lock);
            snprintf(shot, sizeof(shot), "%s/%s.ppm", setting("SIM_SHOTS", "."), name);
            struct timespec until;
            clock_gettime(CLOCK_REALTIME, &until);
            until.tv_sec += 5;
            while (shot[0] && !pthread_cond_timedwait(&shot_done, &shot_lock, &until)) {}
            pthread_mutex_unlock(&shot_lock);
        } else if (sscanf(line, "!key %d %d", &a, &b) == 2) send_event(USB_INPUT_KEY, a, b);
        else if (sscanf(line, "!tap %d", &a) == 1) {
            send_event(USB_INPUT_KEY, a, 1);
            usleep(80000);
            send_event(USB_INPUT_KEY, a, 0);
            usleep(80000);
        } else if (sscanf(line, "!button %d %d", &a, &b) == 2) send_event(USB_INPUT_BUTTON, a, b);
        else if (sscanf(line, "!wheel %d", &a) == 1) send_event(USB_INPUT_WHEEL, 0, a);
        else if (sscanf(line, "!mouse %d %d", &a, &b) == 2) {
            pthread_mutex_lock(&input_lock);
            motion_x += a, motion_y += b;
            pthread_mutex_unlock(&input_lock);
        } else if (sscanf(line, "!touch %d %d", &a, &b) == 2 || !strncmp(line, "!release", 8)) {
            pthread_mutex_lock(&input_lock);
            finger = line[1] == 't';
            if (finger) finger_x = a, finger_y = b;
            finger_changed = true;
            pthread_mutex_unlock(&input_lock);
        } else if (sscanf(line, "!heap %199s", name) == 1) {
            heap_report(name);
            if (traces) trace_request(0);
        }
        else if (!strncmp(line, "!quit", 5)) {
            heap_report("end");
            printf("[sim] %u frames, %u audio blocks with sound\n", frames, loud_blocks);
            fflush(stdout);
            _exit(0);
        } else printf("[sim] unknown: %s", line);
    }
    return NULL;
}

void app_main(void);
static void *game(void *task)
{
    current = task;
    app_main();
    return NULL;
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    // The board's drivers, ESP-Hosted and task stacks live in internal RAM before the game starts (assumed size),
    // and app_main's own stack.
    heap_caps_malloc(SIM_SRAM_DRIVERS, MALLOC_CAP_INTERNAL);
    heap_caps_malloc(SIM_MAIN_STACK, MALLOC_CAP_INTERNAL);
    main_stack = mmap(NULL, SIM_STACK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    memset(main_stack, 0xa5, SIM_STACK);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstack(&attr, main_stack, SIM_STACK);
    pthread_t thread, input;
    static struct sim_task task;
    task.notify = sim_sem_create(0, 1 << 20, false);
    pthread_create(&input, NULL, console, NULL);
    pthread_create(&thread, &attr, game, &task);
    pthread_join(thread, NULL);
    return 0;
}
