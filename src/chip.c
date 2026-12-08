// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Parrot Cart contributors
//
// chip.c -- the console's sound chip as the games' music sets it (chip.h).
#include "chip.h"

static uint16_t tone[3];
static uint8_t att[4] = {15, 15, 15, 15};
static uint8_t noise = 0x04, noise_sent = 0xFF;
static int latch;
static bool muted;

void chip_reset(void) {
    for (int i = 0; i < 3; i++) tone[i] = 0;
    for (int i = 0; i < 4; i++) att[i] = 15;
    noise = 0x04;
    latch = 0;
}

void chip_tone(int v, uint16_t d) {
    if (v >= 0 && v < 3) tone[v] = d & 0x3FF;
}

void chip_atten(int v, uint8_t a) {
    if (v >= 0 && v < 4) att[v] = a > 15 ? 15 : a;
}

void chip_noise(uint8_t c) { noise = c & 7; }

void chip_write(uint8_t b) {
    if (b & 0x80) {
        latch = (b >> 4) & 7;
        const int v = latch >> 1;
        if (latch & 1) att[v] = b & 15;
        else if (v == 3) noise = b & 7;
        else tone[v] = (uint16_t)((tone[v] & 0x3F0) | (b & 15));
    } else {
        const int v = latch >> 1;
        if (latch & 1) att[v] = b & 15;
        else if (v < 3) tone[v] = (uint16_t)((tone[v] & 15) | (b & 0x3F) << 4);
    }
}

void chip_mute(bool on) { muted = on; }

int chip_bytes(uint8_t *o) {
    int n = 0;
    for (int v = 0; v < 3; v++) {
        o[n++] = (uint8_t)(0x80 | v << 5 | (tone[v] & 15));
        o[n++] = (uint8_t)(tone[v] >> 4 & 0x3F);
        o[n++] = (uint8_t)(0x90 | v << 5 | (muted ? 15 : att[v]));
    }
    // the noise's control only when it changes: writing it starts the noise again
    if (noise != noise_sent) {
        o[n++] = (uint8_t)(0xE0 | noise);
        noise_sent = noise;
    }
    o[n++] = (uint8_t)(0xF0 | (muted ? 15 : att[3]));
    return n;
}
