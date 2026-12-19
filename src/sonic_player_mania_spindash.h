// SPDX-License-Identifier: GPL-3.0-or-later
// Optional normal-character Spin Dash physics. Rush owns its crouch, charge,
// animation, dust, sound, facing and roll transition. Only a positively
// identified, uninterrupted charge can replace its release velocity.
#pragma once
#include <cstdint>

namespace sonic_mania {
inline constexpr uint32_t kSpinCrouchState = 0x0234BCE4u;
inline constexpr uint32_t kSpinChargeState = 0x0234B810u;
inline constexpr uint32_t kSpinRollState   = 0x0234BB0Cu;
struct SpinCharge {
    uint32_t owner = 0;
    uint64_t tick = 0;
    uint8_t character = 0;
    uint32_t energy = 0; // internal fractional charge units, Q16

    // Zero means no override. Caller supplies the real isolated actor and an
    // ordinary grounded-mode gate. Never borrow a partially seen stock charge.
    int32_t step(bool eligible, uint32_t work, uint8_t id, uint64_t now,
                 uint32_t before, uint32_t after, uint16_t held,
                 uint16_t pressed, int16_t stock_ground) {
        constexpr uint16_t down = 0x80u, jump = 0x3u;
        if (!eligible || !work || id > 1u) { *this = {}; return 0; }
        if (owner == work && character == id && tick == now) return 0;
        if (before == kSpinCrouchState && after == kSpinChargeState &&
            (held & down) && (pressed & jump)) {
            owner = work; character = id; tick = now; energy = 0;
            return 0; // activating the crouched move is not a rev
        }
        if (owner != work || character != id || now - tick != 1 ||
            before != kSpinChargeState) { *this = {}; return 0; }
        const bool charging = (held & down) && after == kSpinChargeState;
        const bool releasing = !(held & down) && after == kSpinRollState;
        if (!charging && !releasing) { *this = {}; return 0; }
        tick = now;
        if (pressed & jump) {
            energy += 2u << 16;
            constexpr uint32_t full = 9u << 16;
            if (energy > full) energy = full;
        } else {
            energy -= energy / 32u;
        }
        if (!releasing) return 0;
        // Only completed charge units contribute half a pixel/tick each.
        const int32_t launch = (8 << 16) + static_cast<int32_t>(energy >> 16) * 32768;
        *this = {};
        // The stock release is nonzero and already uses the real facing bit.
        return stock_ground < 0 ? -launch : stock_ground > 0 ? launch : 0;
    }
};
} // namespace sonic_mania
