// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

// Runtime bridge for opt-in Mania-style movement. These functions only write
// guest memory when PC Settings selects Mania-style; Original mode is a
// read-only fast path.
extern "C" void nds_sonic_mania_callback_before(uint32_t work, uint32_t state);
extern "C" void nds_sonic_mania_callback_after(uint32_t work);
extern "C" void nds_sonic_mania_integrate_after(uint32_t work);
