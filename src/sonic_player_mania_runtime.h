// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

// Serialized with the simulation by PC Settings. Clears pending snapshots
// and dash charges on every actual change, even if no guest tick elapsed.
void sonic_mania_reset_for_style_change();

// Guest RAM has just been imported; discard caches without restoring any
// fields from the previous timeline into the new guest state.
void sonic_mania_discard_for_state_load();

// Runtime bridge for opt-in Mania-style movement. In stable Original mode
// every hook is a no-op or returns the unchanged native operand.
extern "C" void nds_sonic_mania_callback_before(uint32_t work, uint32_t state);
extern "C" void nds_sonic_mania_callback_after(uint32_t work);
extern "C" void nds_sonic_mania_integrate_after(uint32_t work);
extern "C" void nds_sonic_mania_water_before(uint32_t work);
extern "C" void nds_sonic_mania_water_after(uint32_t work);
extern "C" uint32_t nds_sonic_mania_drop_landing(uint32_t work, uint32_t native);
extern "C" bool nds_sonic_mania_drop_charged(uint32_t work);
