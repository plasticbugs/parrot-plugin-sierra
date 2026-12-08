// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Parrot Cart contributors
//
// heap.c -- the plugin's heap in the 8 MB PSRAM (cvpsram.h): newlib's
// malloc grows through _sbrk, and this one hands it the PSRAM, through the
// XIP cache. The engine's heap (its screens, the game's resources) is a few
// MB. SRAM keeps the stacks, the console's lists and the picture.
// heap_init() before the first malloc. An XIP plugin brings its own _sbrk
// (sdk/cvplugin.cmake). On the computer (the simulator) it's the system's.
#include <errno.h>
#include <stddef.h>
#include <stdint.h>

#include "heap.h"

#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#include "cvpsram.h"

static uint8_t *top, *lim;

void heap_init(void) {
    top = CVPSRAM_CACHED;
    lim = CVPSRAM_CACHED + CVPSRAM_SIZE;
}

void *_sbrk(int incr) {
    if (!top || (incr > 0 ? (uint32_t)(lim - top) < (uint32_t)incr : top + incr < CVPSRAM_CACHED)) {
        errno = ENOMEM;
        return (void *)-1;
    }
    uint8_t *prev = top;
    top += incr;
    return prev;
}

uint32_t heap_used(void) { return top ? (uint32_t)(top - CVPSRAM_CACHED) : 0; }
#else
void heap_init(void) {}
uint32_t heap_used(void) { return 0; }
#endif
