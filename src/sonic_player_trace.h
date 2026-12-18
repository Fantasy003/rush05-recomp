// SPDX-License-Identifier: GPL-3.0-or-later
// Hooks for the shared ARM9 player task update (0x0206C3D0). They record the
// active player task around the state callback boundary (0x0206C528 before
// blx r1, 0x0206C52C after the callback and before the optional 0x020694B0
// integration call) and forward movement control to the opt-in Mania-style
// bridge (which is read-only when PC Settings keeps Original physics).
#pragma once

#include <cstdint>

#ifdef __cplusplus
extern "C" {
#endif

void nds_sonic_player_callback_before(uint32_t work, uint32_t state);
void nds_sonic_player_callback_after(uint32_t work);
// Runs after the optional 0x020694B0 integration call at 0x0206C540.
void nds_sonic_player_integrate_after(uint32_t work);
// Private test-only hook at stage setup (0x0204C25C). It writes the copied
// profile's stage character selector only while the arm file named by
// NDS_SONIC_TEST_CHARACTER_ARM exists and NDS_SONIC_TEST_CHARACTER is 0/1.
void nds_sonic_test_stage_character_hook(void);

#ifdef __cplusplus
}
#endif
