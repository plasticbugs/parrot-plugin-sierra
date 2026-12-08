// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Parrot Cart contributors
//
// sound.h -- the games' music and sound on the console's PSG (sound.cpp).
#pragma once

// AGI's sound: a 60th of a second on (the cart calls it 60 times a second)
void cartsound_tick60(void);
