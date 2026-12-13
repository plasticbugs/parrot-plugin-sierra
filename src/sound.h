// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Parrot Cart contributors
//
// sound.h -- the games' music and sound on the console's PSG (sound.cpp).
#pragma once

// AGI's sound: a 60th of a second on (the cart calls it 60 times a second)
void cartsound_tick60(void);

#include <stdint.h>

// A computer on the cart's USB port: SCI's music goes to it as MIDI, for an
// MT-32 there (ScummVM's MT-32 player), and the PSG is free for samples
bool cartsound_midi(void);
// Each MIDI message waits in a queue with the time it was meant for, and
// goes out MIDI_LEAD_MS after that (sound.cpp). cartsound_midi_start() before
// the first cartsound_midi_task(); cartsound_midi_task() every millisecond,
// from one place only (cart.cpp's tick): it sends what's due and runs
// cvusb_task(), all of the USB's work while a computer has the port.
void cartsound_midi_start(void);
void cartsound_midi_task(uint32_t now_us);
// MIDI messages dropped (the queue full), and the most one went out after
// its time and the lead, in microseconds
uint32_t cartsound_midi_lost(void);
uint32_t cartsound_midi_late_max(void);
