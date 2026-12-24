#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* A game module from the "modules" partition: "client", "server" or "cs-client". */
bool xash_module_find(const char *name, const uint8_t **data, size_t *size);
