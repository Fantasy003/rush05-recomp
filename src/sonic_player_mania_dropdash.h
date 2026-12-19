// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace sonic_mania {

// State is scoped to one deliberately started and continuously owned jump.
// Values are not stored in (or borrowed from) the emulated character.
struct DropDash {
    enum Phase : uint8_t { Off, AwaitSecondPress, Charging, Ready } phase = Off;
    uint8_t ticks = 0;
    bool routed = false;
    bool left = false;

    void reset() { *this = {}; }
    void jumped() { reset(); phase = AwaitSecondPress; }
    bool ready() const { return phase == Ready; }

    // In the charged state, releasing before touching the floor cancels
    // the move; this transition does not itself apply an air physics step.
    bool cancel_on_release(bool held) {
        if (ready() && !held) { reset(); return true; }
        return false;
    }
    void after_air_step(bool pressed, bool held, int32_t vertical, int32_t jump_cap) {
        if (vertical < -jump_cap) return;
        if (phase == AwaitSecondPress) {
            if (pressed) phase = Charging;
            return; // the qualifying edge is not itself a charge tick
        }
        // Below full charge, unheld ticks pause progress; they don't erase
        // it. Only full charge gains the cancel-on-release state.
        if (phase == Charging && held && ++ticks >= 20) phase = Ready;
    }
};

inline constexpr uint32_t kOrdinaryLandingInit = 0x0234C3B4u;
inline constexpr uint32_t kOrdinaryRollInit = 0x0234BC30u;
inline constexpr uint16_t drop_jump_mask(bool alternate_jumps) {
    return alternate_jumps ? 3u : 1u;
}

// Ground contact supplies both native-facing direction and the projected
// landing momentum. With no input keep current facing; left wins a tie.
inline bool drop_faces_left(uint16_t held, bool previous_left) {
    return (held & 0x20u) ? true : ((held & 0x10u) ? false : previous_left);
}

inline int32_t drop_release_velocity(int32_t ground, int32_t vx, uint8_t angle, bool left) {
    const int32_t impulse = left ? -0x80000 : 0x80000;
    auto floor_div = [](int32_t value, int div) -> int32_t {
        return value >= 0 ? value / div : -static_cast<int32_t>((-static_cast<int64_t>(value) + div - 1) / div);
    };
    if (left ? vx <= 0 : vx >= 0) {
        const int32_t launch = impulse + floor_div(ground, 4);
        if (left) return launch < -0xC0000 ? -0xC0000 : launch;
        return launch > 0xC0000 ? 0xC0000 : launch;
    }
    return impulse + (angle ? floor_div(ground, 2) : 0);
}

} // namespace sonic_mania
