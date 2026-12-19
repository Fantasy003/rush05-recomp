// SPDX-License-Identifier: GPL-3.0-or-later
// Minimal guest-RAM / tick / physics-style interface used by the Mania-style
// movement bridge. Production definitions live in
// sonic_player_mania_runtime.cpp; the game-free runtime test supplies fake
// implementations so the real callbacks are exercised directly.
#pragma once

#include <cstdint>

namespace sonic_mania_platform {

uint8_t read_u8(uint32_t address);
int16_t read_s16(uint32_t address);
uint32_t read_u32(uint32_t address);
void write_u16(uint32_t address, int16_t value);
void write_u32(uint32_t address, uint32_t value);
uint64_t tick();
int physics_style();
uint16_t jump_mask();

} // namespace sonic_mania_platform
