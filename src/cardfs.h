// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Parrot Cart contributors
//
// cardfs.h -- the card for the engine (cardfs.c): mounted once, its files
// read by many at once, and the saves' own files written in place.
#pragma once
#include <stdbool.h>
#include <stdint.h>

// cvsd.h checks sizes with C11's _Static_assert: C++ gets static_assert
// when its headers don't give that name (glibc; newlib and the Mac's do)
#if defined(__cplusplus) && !defined(_Static_assert)
#define _Static_assert static_assert
#endif
#include "cvsd.h"                   // and ../sdplayer/fsro.h

#ifdef __cplusplus
extern "C" {
#endif

bool cardfs_mount(void);                // the card started (or carried on from the menu) and mounted
fs_t *cardfs_fs(void);                  // NULL until mounted
int cardfs_mkdirs(const char *path);    // FS_OK: the folder is there now
uint32_t cardfs_size(const char *dir, const char *name);   // 0: not there
int cardfs_write_file(const char *dir, const char *name, const uint8_t *data, uint32_t len, uint32_t room);
int cardfs_read_file(const char *dir, const char *name, uint8_t *data, uint32_t len);
int cardfs_delete(const char *dir, const char *name);   // one of ours

#ifdef __cplusplus
}
#endif
