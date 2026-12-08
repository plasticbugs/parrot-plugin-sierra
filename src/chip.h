// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Parrot Cart contributors
//
// chip.h -- the console's sound chip as the games' music sets it (chip.c).
//
// The ColecoVision's SN76489 runs at 3,579,545 Hz, the PCjr's and the
// Tandy's chip and clock, so a game's PCjr sound (AGI's, SCI's Tandy
// tracks) is the chip's own numbers. Each TV frame's list carries the
// whole chip (chip_bytes()): a byte the console misread is put right a
// frame later.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CHIP_MAX_BYTES 11

void chip_reset(void);
void chip_tone(int voice, uint16_t divider);     // voices 0-2, 10 bits
void chip_atten(int voice, uint8_t atten);       // voices 0-3 (3: the noise), 0 loudest, 15 off
void chip_noise(uint8_t ctrl);                   // the noise's 3 bits: white (4) and its rate (0-3)
void chip_write(uint8_t b);                      // a byte as the chip takes it
void chip_mute(bool on);                         // all four off (the game's sound off), the state kept
int chip_bytes(uint8_t *out);                    // the list's bytes, CHIP_MAX_BYTES at most

#ifdef __cplusplus
}
#endif
