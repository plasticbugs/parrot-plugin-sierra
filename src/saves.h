// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Parrot Cart contributors
//
// saves.h -- the games' saves on the card, in the game's folder (saves.cpp).
#pragma once
#include <stdint.h>

namespace Common { class SaveFileManager; }

Common::SaveFileManager *cartsaves_create(const char *game_dir);
void cartsaves_counts(uint32_t *written, uint32_t *failed);
