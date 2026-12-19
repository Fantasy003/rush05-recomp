// SPDX-License-Identifier: GPL-3.0-or-later
// Game-free movement helpers for the opt-in Mania-style physics mode.
//
// All internal velocities are Q16 pixel/tick values, the same scale as the
// measured reference telemetry; Rush's player work stores Q8 values, so the
// bridge rounds only when publishing fields to guest memory. Constants come
// from fixed-input measurements of ordinary ground, roll and air movement.
#pragma once

#include <cstdint>

namespace sonic_mania {

// Shared ordinary state callbacks in the USA gameplay overlay (both
// characters dispatch through these, with per-character data in work+0x300).
inline constexpr uint32_t kStateIdle = 0x0234BFA0u;
inline constexpr uint32_t kStateGround = 0x0234AEC8u;
inline constexpr uint32_t kStateRoll = 0x0234BB0Cu;
inline constexpr uint32_t kStateAir = 0x0234A288u;

// Q16 (1/65536 px per tick) movement constants; divide by 256 for Rush's Q8.
inline constexpr int32_t kTopSpeed = 1536 * 256;
inline constexpr int32_t kGroundAcceleration = 12 * 256;
inline constexpr int32_t kGroundDeceleration = 12 * 256;
inline constexpr int32_t kSkidSpeed = 128 * 256;
inline constexpr int32_t kGroundSlopeCoefficient = 32;
inline constexpr int32_t kGroundCoastSlopeThreshold = 32 * 256;
inline constexpr int32_t kRollFriction = 6 * 256;
inline constexpr int32_t kRollOppositeBraking = 32 * 256;
inline constexpr int32_t kRollSlopeLow = 20;
inline constexpr int32_t kRollSlopeHigh = 80;
inline constexpr int32_t kRollMaxSpeed = 4608 * 256;
inline constexpr int32_t kAirAcceleration = 24 * 256;
inline constexpr int32_t kAirGravity = 56 * 256;
inline constexpr int32_t kJumpCap = 1024 * 256;
inline constexpr int32_t kJumpForce = 1720 * 256;
inline constexpr int32_t kRisingDragCeiling = -1024 * 256;
inline constexpr int32_t kLandingSpeedCap = 24 * 256 * 256;
inline constexpr int32_t kDefaultTerminal = 3840 * 256; // Rush stock cap
// Flat jump trajectories are measured on the player's raw collision position:
// full jump rise 106.5625 px (apex 30 ticks after the press), one-tick tap rise
// 45.3125 px (apex 19). Mania's reference telemetry shifts the reported center
// by its 5 px hitbox convention, so its normalized figures are 101.5625 and
// 40.3125 px. The runtime never writes work+0x4C or otherwise shifts collision.

// Input bits in work+0x420/+0x422 (active-high logical buttons).
inline constexpr uint16_t kHeldJumpMask = 0x0003u;
inline constexpr uint16_t kHeldLeft = 0x0020u;
inline constexpr uint16_t kHeldRight = 0x0010u;

// State flags / character flag words checked for stock special handoff.
inline constexpr uint32_t kStateFlagGrounded = 0x00000001u;
inline constexpr uint32_t kStateFlagSlope = 0x00000040u;
inline constexpr uint32_t kStateFlagGravity = 0x00000080u;
inline constexpr uint32_t kStateFlagDirectAngle = 0x00008000u;
inline constexpr uint32_t kStateFlagSlopeForce = 0x00020000u;
inline constexpr uint32_t kStateFlagBoost = 0x02000000u;
inline constexpr uint32_t kStateFlagSkipIntegration = 0x00002000u;
inline constexpr uint32_t kCharFlagBoostMask = 0x00000180u;
inline constexpr uint32_t kCharFlagScriptedLaunch = 0x00000002u;
// Bits 21/22 mark staged intro auto-run; bits 14/15 mark stock air
// dash/trick action states (which keep the shared air callback). Bit 14
// (0x4000) is set by Down+B trick input during air in Leaf Storm traces.
inline constexpr uint32_t kCharFlagIntroAuto = 0x00600000u;
inline constexpr uint32_t kCharFlagAirAction = 0x0000C000u;
inline constexpr uint32_t kCharFlagScriptedAuto = 0x0060C000u;

// Arithmetic right shift (floor), matching the sign behaviour of the guest
// code and avoiding implementation-defined signed right shifts here.
inline int32_t asr32(int32_t value, unsigned shift) {
    if (shift == 0u) return value;
    if (value >= 0) return value >> shift;
    const int64_t magnitude = -static_cast<int64_t>(value);
    const int64_t rounded = (magnitude + ((int64_t(1) << shift) - 1)) >> shift;
    return static_cast<int32_t>(-rounded);
}

inline int64_t asr64(int64_t value, unsigned shift) {
    if (shift == 0u) return value;
    if (value >= 0) return value >> shift;
    const int64_t magnitude = -value;
    const int64_t rounded = (magnitude + ((int64_t(1) << shift) - 1)) >> shift;
    return -rounded;
}

// Rush's Q12 sine/cosine table converts to the measured Q8 angles by
// truncating toward zero (e.g. -401 -> -25).
inline int32_t sin_q8_from_q12(int16_t sin_q12) {
    return static_cast<int32_t>(sin_q12) / 16;
}
inline int32_t cos_q8_from_q12(int16_t cos_q12) {
    return static_cast<int32_t>(cos_q12) / 16;
}

inline int32_t slope_ground_delta(int32_t sin_q8) {
    return kGroundSlopeCoefficient * sin_q8;
}
inline int32_t slope_roll_low(int32_t sin_q8) { return kRollSlopeLow * sin_q8; }
inline int32_t slope_roll_high(int32_t sin_q8) { return kRollSlopeHigh * sin_q8; }

// Converts a Q16 value to the signed Q8 work field, rounding to nearest and
// clamping to int16.
inline int16_t q16_to_q8(int32_t value) {
    int64_t scaled;
    if (value >= 0)
        scaled = (static_cast<int64_t>(value) + 128) >> 8;
    else
        scaled = -((-static_cast<int64_t>(value) + 128) >> 8);
    if (scaled > 32767) return 32767;
    if (scaled < -32768) return -32768;
    return static_cast<int16_t>(scaled);
}

inline int32_t abs32(int32_t value) { return value < 0 ? -value : value; }

struct MotionState {
    int32_t ground_q16 = 0;
    int32_t vx_q16 = 0;
    int32_t vy_q16 = 0;
    int32_t control_lock = 0;
    bool jump_cap_active = false;
};

// One ordinary ground-frame update (acceleration/braking/coast/slope force).
inline void ground_step(MotionState& s, uint16_t held, uint8_t angle,
                        int32_t sin_q8) {
    const bool left = (held & kHeldLeft) != 0;
    const bool right = (held & kHeldRight) != 0;
    const int32_t slope = slope_ground_delta(sin_q8);

    if (s.control_lock > 0) {
        --s.control_lock;
        s.ground_q16 += slope;
        return;
    }

    if (left && s.ground_q16 > -kTopSpeed) {
        if (s.ground_q16 <= 0) {
            s.ground_q16 -= kGroundAcceleration;
        } else if (s.ground_q16 < kSkidSpeed) {
            s.ground_q16 = -kSkidSpeed;
        } else {
            s.ground_q16 -= kSkidSpeed;
        }
    }
    if (right && s.ground_q16 < kTopSpeed) {
        if (s.ground_q16 >= 0) {
            s.ground_q16 += kGroundAcceleration;
        } else if (s.ground_q16 > -kSkidSpeed) {
            s.ground_q16 = kSkidSpeed;
        } else {
            s.ground_q16 += kSkidSpeed;
        }
    }

    if (left || right) {
        s.ground_q16 += slope;
        if (right && !left) {
            if (angle > 0xC0u && angle < 0xE4u &&
                s.ground_q16 > -0x20000 && s.ground_q16 < 0x28000) {
                s.control_lock = 30;
            }
        } else if (left && !right) {
            if (angle > 0x1Cu && angle < 0x40u &&
                s.ground_q16 > -0x28000 && s.ground_q16 < 0x20000) {
                s.control_lock = 30;
            }
        }
    } else {
        if (s.ground_q16 <= 0) {
            s.ground_q16 += kGroundDeceleration;
            if (s.ground_q16 > 0) s.ground_q16 = 0;
        } else {
            s.ground_q16 -= kGroundDeceleration;
            if (s.ground_q16 < 0) s.ground_q16 = 0;
        }
        if (s.ground_q16 > kGroundCoastSlopeThreshold ||
            s.ground_q16 < -kGroundCoastSlopeThreshold) {
            s.ground_q16 += slope;
        }
        if (angle > 0xC0u && angle < 0xE4u &&
            abs32(s.ground_q16) < 256 * 256) {
            s.control_lock = 30;
        }
        if (angle > 0x1Cu && angle < 0x40u &&
            abs32(s.ground_q16) < 256 * 256) {
            s.control_lock = 30;
        }
    }
}

// Returns true when the roll crosses zero and returns to the ground state.
inline bool roll_step(MotionState& s, uint16_t held, int32_t sin_q8) {
    const int32_t initial = s.ground_q16;
    const bool left = (held & kHeldLeft) != 0;
    const bool right = (held & kHeldRight) != 0;

    if (right && s.ground_q16 < 0) s.ground_q16 += kRollOppositeBraking;
    if (left && s.ground_q16 > 0) s.ground_q16 -= kRollOppositeBraking;

    if (s.ground_q16 != 0) {
        if (s.ground_q16 < 0) {
            s.ground_q16 += kRollFriction;
            if (sin_q8 >= 0)
                s.ground_q16 += slope_roll_low(sin_q8);
            else
                s.ground_q16 += slope_roll_high(sin_q8);
            if (s.ground_q16 < -kRollMaxSpeed) s.ground_q16 = -kRollMaxSpeed;
        } else {
            s.ground_q16 -= kRollFriction;
            if (sin_q8 <= 0)
                s.ground_q16 += slope_roll_low(sin_q8);
            else
                s.ground_q16 += slope_roll_high(sin_q8);
            if (s.ground_q16 > kRollMaxSpeed) s.ground_q16 = kRollMaxSpeed;
        }
    } else {
        s.ground_q16 += slope_roll_high(sin_q8);
    }

    const bool crossed = (s.ground_q16 >= 0 && initial <= 0) ||
                         (s.ground_q16 <= 0 && initial >= 0);
    if (crossed) {
        s.ground_q16 = 0;
        return true;
    }
    return false;
}

// Air order: friction/steering uses the pre-gravity vertical velocity, then
// gravity plus the one-time jump-release clamp/drag are applied.
inline void air_friction(MotionState& s, uint16_t held) {
    if (s.vy_q16 > kRisingDragCeiling && s.vy_q16 < 0) {
        s.vx_q16 -= asr32(s.vx_q16, 5);
    }
    if ((held & kHeldLeft) != 0 && s.vx_q16 > -kTopSpeed) {
        s.vx_q16 -= kAirAcceleration;
    }
    if ((held & kHeldRight) != 0 && s.vx_q16 < kTopSpeed) {
        s.vx_q16 += kAirAcceleration;
    }
}

struct AirGravityResult {
    int32_t vy_q16 = 0;
    bool clamped = false;
    bool release_dragged = false;
};

inline AirGravityResult air_gravity(MotionState& s, uint16_t held,
                                    int32_t terminal_q16 = kDefaultTerminal) {
    AirGravityResult result;
    int32_t vy = s.vy_q16 + kAirGravity;
    if (s.jump_cap_active && (held & kHeldJumpMask) == 0u &&
        vy < -kJumpCap) {
        s.vx_q16 -= asr32(s.vx_q16, 5);
        vy = -kJumpCap;
        result.clamped = true;
        result.release_dragged = true;
    }
    if (vy > terminal_q16) vy = terminal_q16;
    s.vy_q16 = vy;
    result.vy_q16 = vy;
    return result;
}

struct JumpVelocity {
    int32_t vx_q16 = 0;
    int32_t vy_q16 = 0;
};

// Jump velocity from ground speed and surface angle. Uses the Q12 Rush
// sine/cosine values directly; flat angle 0 gives (ground, -1720 Q8).
inline JumpVelocity jump_launch(int32_t ground_q16, int16_t sin_q12,
                                int16_t cos_q12) {
    JumpVelocity result;
    const int64_t vx = static_cast<int64_t>(ground_q16) * cos_q12 +
                       static_cast<int64_t>(kJumpForce) * sin_q12;
    const int64_t vy = static_cast<int64_t>(ground_q16) * sin_q12 -
                       static_cast<int64_t>(kJumpForce) * cos_q12;
    result.vx_q16 = static_cast<int32_t>(asr64(vx, 12));
    result.vy_q16 = static_cast<int32_t>(asr64(vy, 12));
    return result;
}

// Air-to-ground conversion used when a jump/fall lands on a surface angle.
inline int32_t landing_speed_q16(int32_t vx_q16, int32_t vy_q16,
                                 uint8_t angle) {
    int32_t speed = 0;
    const int32_t vy_half = asr32(vy_q16, 1);
    if (angle < 0x80u) {
        if (angle < 0x10u)
            speed = vx_q16;
        else if (angle >= 0x20u)
            speed = (abs32(vx_q16) <= abs32(vy_q16)) ? vy_q16 : vx_q16;
        else
            speed = (abs32(vx_q16) <= abs32(vy_half)) ? vy_half : vx_q16;
    } else if (angle > 0xF0u) {
        speed = vx_q16;
    } else if (angle <= 0xE0u) {
        speed = (abs32(vx_q16) <= abs32(vy_q16)) ? -vy_q16 : vx_q16;
    } else {
        speed = (abs32(vx_q16) <= abs32(vy_half)) ? -vy_half : vx_q16;
    }
    if (speed > kLandingSpeedCap) speed = kLandingSpeedCap;
    if (speed < -kLandingSpeedCap) speed = -kLandingSpeedCap;
    return speed;
}

// ---------------------------------------------------------------------------
// Ownership / handoff rules (pure, shared with the runtime hooks and tests).
// ---------------------------------------------------------------------------

enum class MotionMode { None, Ground, Roll, Air };
enum class TickUpdate {
    None, Ground, Roll, AirJump, AirFall, AirContinue, AirLanding
};

inline bool state_is_ground(uint32_t state) {
    return state == kStateIdle || state == kStateGround;
}
inline bool state_is_roll(uint32_t state) { return state == kStateRoll; }
inline bool state_is_air(uint32_t state) { return state == kStateAir; }
inline bool state_is_ordinary(uint32_t state) {
    return state_is_ground(state) || state_is_roll(state) || state_is_air(state);
}

inline bool boost_flags_active(uint32_t sf, uint32_t f32c) {
    return (sf & kStateFlagBoost) != 0u ||
           (f32c & kCharFlagBoostMask) != 0u;
}

struct DecisionInput {
    uint32_t pre_state = 0;
    uint32_t post_state = 0;
    uint32_t pre_sf = 0;
    uint32_t post_sf = 0;
    uint32_t pre_f32c = 0;
    uint32_t post_f32c = 0;
    uint16_t held = 0;
    uint16_t pressed = 0;
    uint32_t char_id = 0;
    bool air_owned_before = false;
    bool continuous = true;
    bool scripted_flag_new = false;
};

struct Decision {
    TickUpdate update = TickUpdate::None;
    MotionMode next_mode = MotionMode::None;
    bool jump_from_ground = false;
    bool roll_entry = false;
    bool mark_air_owned = false;
    bool jump_cap_active = false;
};

inline Decision decide_tick(const DecisionInput& in) {
    Decision d;
    const bool pre_ground = state_is_ground(in.pre_state);
    const bool pre_roll = state_is_roll(in.pre_state);
    const bool pre_air = state_is_air(in.pre_state);
    const bool post_ground = state_is_ground(in.post_state);
    const bool post_roll = state_is_roll(in.post_state);
    const bool post_air = state_is_air(in.post_state);
    const bool boost = boost_flags_active(in.post_sf, in.post_f32c) ||
                       boost_flags_active(in.pre_sf, in.pre_f32c);
    const bool scripted_auto =
        ((in.pre_f32c | in.post_f32c) & kCharFlagScriptedAuto) != 0u;
    const bool skip_integration =
        ((in.pre_sf | in.post_sf) & kStateFlagSkipIntegration) != 0u;
    const bool launch_flag_active =
        ((in.pre_f32c | in.post_f32c) & kCharFlagScriptedLaunch) != 0u;

    // Shared-state handoffs to stock movement: invalid character slot, boost,
    // scripted auto-run/trick actions, a state that asks the task update to
    // skip 0x020694B0 integration, or a newly-raised scripted launch flag
    // (even if a jump press lands on the same tick).
    if (in.char_id > 1u || boost || scripted_auto || skip_integration ||
        in.scripted_flag_new) {
        return d;
    }

    const bool jump_press = (in.pressed & 0x0003u) != 0u;

    if (pre_ground) {
        if (post_ground) {
            d.update = TickUpdate::Ground;
            d.next_mode = MotionMode::Ground;
            return d;
        }
        if (post_roll) {
            // The ground update ran before the roll action on this tick.
            d.update = TickUpdate::Ground;
            d.next_mode = MotionMode::Roll;
            d.roll_entry = true;
            return d;
        }
        if (post_air && jump_press) {
            d.update = TickUpdate::AirJump;
            d.next_mode = MotionMode::Air;
            d.jump_from_ground = true;
            d.mark_air_owned = true;
            d.jump_cap_active = true;
            return d;
        }
        if (post_air && !launch_flag_active) {
            // Ordinary ledge walk-off without jump or launch flags: take air
            // ownership so Mania air control starts from the ground velocity.
            d.update = TickUpdate::AirFall;
            d.next_mode = MotionMode::Air;
            d.mark_air_owned = true;
            return d;
        }
        // Scripted launch, spring, boost, etc.: leave movement to stock and
        // stay unowned until ordinary ground.
        return d;
    }

    if (pre_roll) {
        if (post_air && jump_press) {
            d.update = TickUpdate::AirJump;
            d.next_mode = MotionMode::Air;
            d.mark_air_owned = true;
            d.jump_cap_active = true;
            return d;
        }
        if (post_air && !launch_flag_active) {
            d.update = TickUpdate::AirFall;
            d.next_mode = MotionMode::Air;
            d.mark_air_owned = true;
            return d;
        }
        if (post_air) {
            return d;
        }
        if (post_roll) {
            d.update = TickUpdate::Roll;
            d.next_mode = MotionMode::Roll;
            return d;
        }
        if (post_ground) {
            // Stock roll exit: apply the roll step, then hand ground back.
            d.update = TickUpdate::Roll;
            d.next_mode = MotionMode::Ground;
            return d;
        }
        return d;
    }

    if (pre_air) {
        const bool owned = in.air_owned_before && in.continuous;
        if (!owned) {
            return d;
        }
        if (in.scripted_flag_new || skip_integration) {
            return d;
        }
        // Only ordinary ground/roll landing targets are taken over. An air
        // tick that lands directly into a special callback (rail, boost,
        // Blaze special, etc.) stays with stock even if the pre-callback
        // state flags already report grounded.
        if (post_ground || post_roll) {
            d.update = TickUpdate::AirLanding;
            d.next_mode = MotionMode::Ground;
            return d;
        }
        if (post_air && (in.pre_sf & kStateFlagGrounded) == 0u) {
            d.update = TickUpdate::AirContinue;
            d.next_mode = MotionMode::Air;
            d.mark_air_owned = true;
            return d;
        }
        return d;
    }

    // Special callbacks (boost/ramp, rail, Blaze special, etc.) are never
    // overridden. Ordinary ground can re-enter on a later tick.
    return d;
}

} // namespace sonic_mania
