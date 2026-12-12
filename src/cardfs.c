// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Parrot Cart contributors
//
// cardfs.c -- the engine's files on the cart's card: frank-quest's cabal_fs
// calls (vendor/frank-quest/src/frank_quest_fs.h), which its ScummVM file
// nodes (backends/fs/rp2350) use, made with the SDK's file system (fsro.h)
// and card (cvsd.h) instead of FatFs.
//
// fsro keeps one open file's map. Here each open file takes a copy of it, so
// the engine can have as many files open as it likes (SCI keeps its map and
// a few volumes open at once). Reads only: the saves (saves.cpp) write their
// own files, in place, through cardfs_save_*.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cvsd.h"
#include "frank_quest_fs.h"
#include "cardfs.h"

static fs_t fs;                 // ~13 KB: its maps and its directory buffer
static bool mounted;
static uint8_t sector[512];

void cardfs_wait(void);         // cart.cpp: the console served while the card reads

struct CabalFile {
    fs_ext_t *ext;              // the file's clusters, as fs_open() mapped them
    int next;
    uint32_t nsec, size, pos, cursor;
    uint32_t buf_sec;           // which of its sectors buf holds (~0: none)
    uint8_t buf[512];
};

struct CabalDir {
    fs_dir_t d;
};

bool cardfs_mount(void) {
    if (mounted) return true;
    if (!cvsd_resume() && !cvsd_init()) return false;
    if (fs_mount(&fs, cvsd_read) != FS_OK) return false;
    fs_set_writer(&fs, cvsd_write);
    mounted = true;
    return true;
}

fs_t *cardfs_fs(void) { return mounted ? &fs : NULL; }

CabalFsResult cabal_fs_init(void) { return cardfs_mount() ? CABAL_FS_OK : CABAL_FS_NOT_READY; }
bool cabal_fs_ready(void) { return mounted; }
uint32_t cabal_fs_free_space(void) { return 0; }
void cabal_fs_session_reset(void) {}

// a path as fsro takes it: "" and "/" are the top folder
static const char *fix(const char *path) { return path && path[0] ? path : "/"; }

static bool find(const char *path, fs_file_t *e) {
    if (!mounted) return false;
    path = fix(path);
    if (!strcmp(path, "/")) {
        memset(e, 0, sizeof *e);
        e->is_dir = true;
        return true;
    }
    return fs_find(&fs, path, e) == FS_OK;
}

CabalFile *cabal_file_open(const char *path) {
    fs_file_t e;
    if (!find(path, &e) || e.is_dir) return NULL;
    CabalFile *f = (CabalFile *)calloc(1, sizeof *f);
    if (!f) return NULL;
    f->size = (uint32_t)e.size;
    f->buf_sec = ~0u;
    if (e.size) {
        // A file in more than FS_MAX_EXT pieces opens in fsro (fs.chain),
        // with no table of runs to copy: fs_lba follows the FAT, with fs's
        // one place in it. This keeps a table per open file, so it doesn't
        // open such a file, as before fsro opened them.
        if (fs_open(&fs, &e) != FS_OK || fs.chain) {
            free(f);
            return NULL;
        }
        f->next = fs.next;
        f->nsec = fs.nsec;
        f->ext = (fs_ext_t *)malloc(sizeof(fs_ext_t) * (size_t)fs.next);
        if (!f->ext) {
            free(f);
            return NULL;
        }
        memcpy(f->ext, fs.ext, sizeof(fs_ext_t) * (size_t)fs.next);
    }
    return f;
}

CabalFile *cabal_file_open_write(const char *path) {
    (void)path;
    return NULL;                // the engine's saves go through saves.cpp
}

void cabal_file_close(CabalFile *f) {
    if (!f) return;
    free(f->ext);
    free(f);
}

// a sector of the file -> its LBA on the card (0: past its end), as fs_lba()
static uint32_t lba_of(CabalFile *f, uint32_t sec) {
    if (sec >= f->nsec) return 0;
    const uint32_t ci = sec >> fs.spc_shift;
    int k = (int)f->cursor;
    if (k >= f->next || f->ext[k].fclus > ci) k = 0;
    while (k < f->next && ci >= f->ext[k].fclus + f->ext[k].n) k++;
    if (k == f->next) return 0;
    f->cursor = (uint32_t)k;
    return f->ext[k].lba + ((ci - f->ext[k].fclus) << fs.spc_shift) + (sec & ((1u << fs.spc_shift) - 1));
}

static bool read_sec(CabalFile *f, uint32_t sec, uint8_t *to) {
    const uint32_t lba = lba_of(f, sec);
    if (!lba) return false;
    cardfs_wait();
    return cvsd_read(lba, to);
}

int32_t cabal_file_read(CabalFile *f, void *buffer, uint32_t size) {
    if (!f) return -1;
    uint8_t *d = (uint8_t *)buffer;
    if (f->pos >= f->size) return 0;
    if (size > f->size - f->pos) size = f->size - f->pos;
    uint32_t done = 0;
    while (done < size) {
        const uint32_t sec = f->pos >> 9, off = f->pos & 511;
        uint32_t n = 512 - off;
        if (n > size - done) n = size - done;
        if (off == 0 && n == 512) {
            if (!read_sec(f, sec, d + done)) return done ? (int32_t)done : -1;
        } else {
            if (f->buf_sec != sec) {
                if (!read_sec(f, sec, f->buf)) {
                    f->buf_sec = ~0u;
                    return done ? (int32_t)done : -1;
                }
                f->buf_sec = sec;
            }
            memcpy(d + done, f->buf + off, n);
        }
        done += n;
        f->pos += n;
    }
    return (int32_t)done;
}

int32_t cabal_file_write(CabalFile *f, const void *buffer, uint32_t size) {
    (void)f; (void)buffer; (void)size;
    return -1;
}

CabalFsResult cabal_file_flush(CabalFile *f) { (void)f; return CABAL_FS_OK; }

void *cabal_file_read_all(const char *path, uint32_t *size_out) {
    CabalFile *f = cabal_file_open(path);
    if (!f) return NULL;
    void *b = malloc(f->size ? f->size : 1);
    if (b && cabal_file_read(f, b, f->size) != (int32_t)f->size) {
        free(b);
        b = NULL;
    }
    if (b && size_out) *size_out = f->size;
    cabal_file_close(f);
    return b;
}

uint32_t cabal_file_size(CabalFile *f) { return f ? f->size : 0; }
uint32_t cabal_file_tell(CabalFile *f) { return f ? f->pos : 0; }

CabalFsResult cabal_file_seek(CabalFile *f, uint32_t offset) {
    if (!f) return CABAL_FS_INVALID_PARAM;
    f->pos = offset > f->size ? f->size : offset;
    return CABAL_FS_OK;
}

bool cabal_file_eof(CabalFile *f) { return !f || f->pos >= f->size; }

CabalDir *cabal_dir_open(const char *path) {
    if (!mounted) return NULL;
    CabalDir *d = (CabalDir *)malloc(sizeof *d);
    if (!d) return NULL;
    if (fs_dir_open_path(&fs, &d->d, fix(path)) != FS_OK) {
        free(d);
        return NULL;
    }
    return d;
}

void cabal_dir_close(CabalDir *d) { free(d); }

bool cabal_dir_read(CabalDir *d, CabalDirEntry *entry) {
    for (;;) {
        fs_file_t e;
        if (fs_dir_next(&fs, &d->d, &e) != 1) return false;
        const char *n = d->d.lname[0] ? d->d.lname : e.name;
        if (n[0] == '.') continue;                              // ., .., ._name, .DS_Store
        strncpy(entry->name, n, sizeof entry->name - 1);
        entry->name[sizeof entry->name - 1] = 0;
        entry->size = (uint32_t)e.size;
        entry->isDirectory = e.is_dir;
        return true;
    }
}

bool cabal_path_exists(const char *path) {
    fs_file_t e;
    return find(path, &e);
}

bool cabal_path_is_dir(const char *path) {
    fs_file_t e;
    return find(path, &e) && e.is_dir;
}

CabalFsResult cabal_mkdir(const char *path) { (void)path; return CABAL_FS_ERROR; }
CabalFsResult cabal_remove(const char *path) { (void)path; return CABAL_FS_ERROR; }
void cabal_fs_free(void *ptr) { free(ptr); }

// ---- the saves' own files (saves.cpp) ----------------------------------------------

static int name16(const char *s, uint16_t *n, int max) {
    int k = 0;
    for (; s[k] && k < max; k++) n[k] = (uint8_t)s[k];
    return k;
}

// a folder, one level at a time: found, or made
int cardfs_mkdirs(const char *path) {
    if (!mounted) return FS_EIO;
    char up[256] = "/";
    for (const char *p = path; *p;) {
        if (*p == '/') {
            p++;
            continue;
        }
        uint16_t name[64];
        int n = 0;
        for (; p[n] && p[n] != '/' && n < 64; n++) name[n] = (uint8_t)p[n];
        fs_file_t dir;
        bool made;
        const int r = fs_mkdir(&fs, up, name, n, &dir, &made);
        if (r != FS_OK) return r;
        p += n;
        size_t len = (size_t)(p - path);
        if (len >= sizeof up) return FS_ENAME;
        memcpy(up, path, len);
        up[len] = 0;
    }
    return FS_OK;
}

// the size of `name` in `dir` (0: not there)
uint32_t cardfs_size(const char *dir, const char *name) {
    char path[320];
    fs_file_t e;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    return find(path, &e) && !e.is_dir ? (uint32_t)e.size : 0;
}

// Write `len` bytes as the file `name` in `dir`, in place: the file is made
// at `room` bytes if it isn't there (room >= len), and a file there that is
// too small is deleted and made again (it is one of ours). The bytes go in
// whole sectors; what's past len in the last one is zeros.
int cardfs_write_file(const char *dir, const char *name, const uint8_t *data, uint32_t len, uint32_t room) {
    if (!mounted) return FS_EIO;
    uint16_t n16[64];
    const int n = name16(name, n16, 64);
    uint32_t have = cardfs_size(dir, name);
    if (have && have < len) {
        const int r = fs_delete(&fs, dir, n16, n);
        if (r != FS_OK) return r;
        have = 0;
    }
    fs_file_t f;
    bool made;
    int r = fs_create(&fs, dir, n16, n, have ? have : room, &f, &made);
    if (r != FS_OK) return r;
    r = fs_open(&fs, &f);
    if (r != FS_OK) return r;
    const uint32_t nsec = (len + 511) / 512;
    for (uint32_t s = 0; s < nsec; s++) {
        const uint32_t at = s * 512, k = len - at < 512 ? len - at : 512;
        memset(sector, 0, sizeof sector);
        memcpy(sector, data + at, k);
        cardfs_wait();
        r = fs_write_sec(&fs, s, sector);
        if (r != FS_OK) return r;
    }
    return FS_OK;
}

// Read the first `len` bytes of `name` in `dir` (len up to its size)
int cardfs_read_file(const char *dir, const char *name, uint8_t *data, uint32_t len) {
    char path[320];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    CabalFile *f = cabal_file_open(path);
    if (!f) return FS_ENOFILE;
    const int32_t got = cabal_file_read(f, data, len);
    cabal_file_close(f);
    return got == (int32_t)len ? FS_OK : FS_EIO;
}

int cardfs_delete(const char *dir, const char *name) {
    if (!mounted) return FS_EIO;
    uint16_t n16[64];
    const int n = name16(name, n16, 64);
    return fs_delete(&fs, dir, n16, n);
}
