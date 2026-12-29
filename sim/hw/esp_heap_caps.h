// Gauge preview (sim/): heap queries for the sketch's memory report (numbers are placeholders).
#pragma once
#include <stddef.h>
#include <stdlib.h>

#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_SPIRAM   2
#define MALLOC_CAP_8BIT     4

static inline size_t heap_caps_get_free_size(unsigned) { return 200000; }
static inline size_t heap_caps_get_minimum_free_size(unsigned) { return 180000; }
static inline size_t heap_caps_get_largest_free_block(unsigned) { return 100000; }
static inline void *heap_caps_malloc(size_t n, unsigned) { return malloc(n); }
static inline void *heap_caps_calloc(size_t k, size_t n, unsigned) { return calloc(k, n); }
static inline void heap_caps_free(void *p) { free(p); }
