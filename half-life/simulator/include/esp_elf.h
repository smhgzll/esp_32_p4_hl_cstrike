/* Same shape as espressif/elf_loader for what platform_esp32.c uses; sim.c loads the PC build of the module. */
#pragma once
#include "esp_err.h"
#include <sys/types.h>
struct esp_elfsym { const char *name; void *sym; };
#define ESP_ELFSYM_END { NULL, NULL }
typedef struct { const char *name; void *addr; } sim_symbol;
typedef struct {
    unsigned char *psegment;
    uint32_t svaddr, segment_size, num;
    sim_symbol *symtab;
    void *entry, *library;
} esp_elf_t;
typedef struct { uint8_t *payload; size_t size; } elf_file_t;
int esp_elf_init(esp_elf_t *elf);
int esp_elf_relocate(esp_elf_t *elf, const uint8_t *payload, size_t size);
int esp_elf_request(esp_elf_t *elf, int option, int argc, char *argv[]);
void esp_elf_deinit(esp_elf_t *elf);
static inline int esp_elf_open(elf_file_t *file, const char *path) { (void)file; (void)path; return -1; }
static inline void esp_elf_close(elf_file_t *file) { (void)file; }
static inline int esp_elf_register_symbol(const struct esp_elfsym *table) { (void)table; return 0; }
