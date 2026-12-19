// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>

// Filter the register used for the native wall-grip comparison, not player
// memory or control flow. Called only at the USA overlay's expected opcode.
extern "C" uint32_t nds_sonic_mania_grip_gate(uint32_t work, uint32_t native_abs);

extern "C" uint32_t nds_sonic_mania_roll_down(uint32_t work, uint32_t held);
extern "C" uint32_t nds_sonic_mania_roll_selector(uint32_t work, uint32_t native_speed);
