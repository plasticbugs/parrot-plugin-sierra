// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Parrot Cart contributors
//
// heap.h -- the heap in the PSRAM (heap.c).
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void heap_init(void);
uint32_t heap_used(void);

#ifdef __cplusplus
}
#endif
