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
// MIDI bytes the computer didn't take (its queue full for 100 ms)
uint32_t cartsound_midi_lost(void);
