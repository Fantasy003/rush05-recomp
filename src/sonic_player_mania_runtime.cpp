// SPDX-License-Identifier: GPL-3.0-or-later
// Runtime bridge for the opt-in Mania-style movement mode.
//
// The hooks bracket the state callback (0x0206C528/0x0206C52C) and the
// downstream integration call (0x0206C540). In Mania-style we evaluate the
// ordinary ground/roll/air motion from the pre-callback snapshot, publish the
// resulting velocities to the player work block before 0x020694B0 runs, and
// restore any temporary state-flag/gravity fields immediately after 0x020694B0.
// Original mode performs no writes. The bridge never writes work+0x4C
// (collision/center offset); Mania's 5 px center convention is reporting-only.

#include "sonic_player_mania_runtime.h"
#include "sonic_player_mania.h"
#include "sonic_player_mania_platform.h"
#include "sonic_player_trace_model.h"
#include "sonic_pc_settings.h"

#ifndef SONIC_MANIA_TEST_BRIDGE
#include "runtime_arm.h"
#include "io.h"

namespace sonic_mania_platform {

uint8_t read_u8(uint32_t address) { return bus_read_u8(address); }
int16_t read_s16(uint32_t address) {
    return static_cast<int16_t>(bus_read_u16(address));
}
uint32_t read_u32(uint32_t address) { return bus_read_u32(address); }
void write_u16(uint32_t address, int16_t value) {
    bus_write_u16(address, static_cast<uint16_t>(value));
}
void write_u32(uint32_t address, uint32_t value) {
    bus_write_u32(address, value);
}
uint64_t tick() { return nds_event_counts().vblank9; }
int physics_style() { return sonic_physics_style(); }

} // namespace sonic_mania_platform
#endif

namespace {

using namespace sonic_mania;
using namespace sonic_trace_model;

constexpr uint32_t kTrigTable = 0x0206E470u;

inline uint8_t r8(uint32_t address) {
    return sonic_mania_platform::read_u8(address);
}
inline int16_t rs16(uint32_t address) {
    return sonic_mania_platform::read_s16(address);
}
inline uint16_t r16(uint32_t address) {
    return static_cast<uint16_t>(rs16(address));
}
inline uint32_t r32(uint32_t address) {
    return sonic_mania_platform::read_u32(address);
}
inline void w16(uint32_t address, int16_t value) {
    sonic_mania_platform::write_u16(address, value);
}
inline void w32(uint32_t address, uint32_t value) {
    sonic_mania_platform::write_u32(address, value);
}

struct Snapshot {
    uint32_t work = 0;
    uint64_t tick = 0;
    uint32_t state = 0;
    uint8_t angle = 0;
    uint8_t char_id = 0;
    uint8_t slot = 0;
    int16_t ground = 0;
    int16_t vx = 0;
    int16_t vy = 0;
    int16_t gravity = 0;
    int16_t terminal = 0;
    uint32_t sf = 0;
    uint32_t f32c = 0;
    uint32_t f330 = 0;
    uint16_t held = 0;
    uint16_t pressed = 0;
    uint32_t char_fn = 0;
};

Snapshot capture(uint32_t work, uint64_t tick) {
    Snapshot s{};
    s.work = work;
    s.tick = tick;
    s.state = r32(work + 0x68u);
    s.angle = r8(work + 0x01u);
    s.char_id = r8(work + 0x324u);
    s.slot = r8(work + 0x325u);
    s.ground = rs16(work + 0x34u);
    s.vx = rs16(work + 0x2eu);
    s.vy = rs16(work + 0x30u);
    s.gravity = rs16(work + 0x40u);
    s.terminal = rs16(work + 0x42u);
    s.sf = r32(work + 0x58u);
    s.f32c = r32(work + 0x32cu);
    s.f330 = r32(work + 0x330u);
    s.held = r16(work + 0x420u);
    s.pressed = r16(work + 0x422u);
    s.char_fn = r32(work + 0x344u);
    return s;
}

struct RuntimeState : MotionState {
    bool have_last = false;
    uint32_t last_work = 0;
    uint64_t last_tick = 0;
    MotionMode mode = MotionMode::None;
    bool air_owned = false;
    // Stock intro latch. Only a real staged-intro flag (character bits 21/22)
    // arms this for the current work block; the tail after the flag clears is
    // held in stock until the ordinary ground state reports rest. Any work
    // change or tick discontinuity clears it, and ordinary high-speed entries
    // after collisions/special exits are never latched.
    bool scripted_ground = false;
    uint32_t last_f32c = 0;
    uint16_t last_held = 0;

    bool pending_valid = false;
    Snapshot pending{};

    bool patch_valid = false;
    uint32_t patch_work = 0;
    uint32_t patch_saved_sf = 0;
    uint32_t patch_mask = 0;
    uint32_t patch_forced = 0;
    bool patch_sf_changed = false;
    bool patch_gravity_changed = false;
    int16_t patch_saved_gravity = 0;
};

RuntimeState g;

bool mana_style() {
    return sonic_mania_platform::physics_style() == kSonicPhysicsManiaStyle;
}

void restore_patch() {
    if (!g.patch_valid) return;
    if (valid_work_pointer(g.patch_work)) {
        if (g.patch_sf_changed) {
            const uint32_t current = r32(g.patch_work + 0x58u);
            const uint32_t restored =
                (current & ~g.patch_mask) | (g.patch_saved_sf & g.patch_mask);
            w32(g.patch_work + 0x58u, restored);
        }
        if (g.patch_gravity_changed)
            w16(g.patch_work + 0x40u, g.patch_saved_gravity);
    }
    g.patch_valid = false;
    g.patch_sf_changed = false;
    g.patch_gravity_changed = false;
}

void clear_motion_ownership() {
    g.air_owned = false;
    g.jump_cap_active = false;
    g.control_lock = 0;
    g.mode = MotionMode::None;
}

void handle_disabled_mode() {
    // Restore a still-active integration patch when the option is switched
    // back to Original mid-tick or mid-jump, then leave no internal state.
    restore_patch();
    clear_motion_ownership();
    g.scripted_ground = false;
    g.pending_valid = false;
    g.have_last = false;
    g.last_work = 0;
    g.last_tick = 0;
    g.last_f32c = 0;
    g.last_held = 0;
}

void read_trig(uint8_t angle, int16_t* sin_q12, int16_t* cos_q12) {
    const uint32_t address = kTrigTable + static_cast<uint32_t>(angle) * 64u;
    *sin_q12 = rs16(address);
    *cos_q12 = rs16(address + 2u);
}

void apply_patch(uint32_t work, uint32_t mask, uint32_t forced,
                 bool set_gravity, int16_t gravity) {
    g.patch_valid = true;
    g.patch_work = work;
    g.patch_mask = mask;
    g.patch_saved_sf = r32(work + 0x58u);
    const uint32_t desired =
        (g.patch_saved_sf & ~mask) | (forced & mask);
    g.patch_forced = forced;
    g.patch_sf_changed = desired != g.patch_saved_sf;
    if (g.patch_sf_changed) w32(work + 0x58u, desired);
    g.patch_gravity_changed = false;
    if (set_gravity) {
        const int16_t current = rs16(work + 0x40u);
        if (current != gravity) {
            g.patch_saved_gravity = current;
            g.patch_gravity_changed = true;
            w16(work + 0x40u, gravity);
        }
    }
    if (!g.patch_sf_changed && !g.patch_gravity_changed) {
        g.patch_valid = false;
    }
}

void zero_raw_inputs(uint32_t work) {
    w16(work + 0x36u, 0);
    w16(work + 0x38u, 0);
    w16(work + 0x3au, 0);
}

void publish_ground(uint32_t work) {
    w16(work + 0x34u, q16_to_q8(g.ground_q16));
    w16(work + 0x2eu, 0);
    w16(work + 0x30u, 0);
    zero_raw_inputs(work);
}

constexpr uint32_t kSfGroundMask = kStateFlagGrounded | kStateFlagSlope |
                                   kStateFlagDirectAngle | kStateFlagSlopeForce;
constexpr uint32_t kSfGroundValue = kStateFlagGrounded | kStateFlagSlope;
constexpr uint32_t kSfJumpMask = kStateFlagGrounded | kStateFlagDirectAngle |
                                 kStateFlagSlopeForce;
constexpr uint32_t kSfJumpValue = kStateFlagGrounded | kStateFlagDirectAngle;
constexpr uint32_t kSfAirMask = kStateFlagGrounded | kStateFlagGravity |
                                kStateFlagDirectAngle | kStateFlagSlopeForce;
constexpr uint32_t kSfAirValue = kStateFlagGravity | kStateFlagDirectAngle;
constexpr uint32_t kSfAirClampValue = kStateFlagGrounded | kStateFlagDirectAngle;

} // namespace

extern "C" void nds_sonic_mania_callback_before(uint32_t work, uint32_t state) {
    if (!mana_style()) {
        handle_disabled_mode();
        return;
    }
    const uint32_t current = r32(kPlayerWorkGlobalAddress);
    if (!gate_matches(work, current, state)) return;
    if (r32(work + 0x68u) != state) return;
    const uint64_t tick = sonic_mania_platform::tick();
    g.pending = capture(work, tick);
    g.pending.state = state;
    g.pending_valid = true;
}

extern "C" void nds_sonic_mania_callback_after(uint32_t work) {
    if (!mana_style()) {
        handle_disabled_mode();
        return;
    }
    if (!g.pending_valid || g.pending.work != work) return;
    const uint64_t tick = sonic_mania_platform::tick();
    if (tick != g.pending.tick) {
        g.pending_valid = false;
        return;
    }
    const Snapshot pre = g.pending;
    g.pending_valid = false;
    const uint32_t current = r32(kPlayerWorkGlobalAddress);
    if (!valid_work_pointer(work) || work != current) return;

    restore_patch();
    // Repeated presentation/callback dispatch for the same emulated tick must
    // not apply a second physics step. The first update for (work, tick) owns
    // the tick; duplicates are read-only no-ops.
    if (g.have_last && g.last_work == work && g.last_tick == tick) {
        return;
    }

    Snapshot post = capture(work, tick);
    const bool continuous =
        g.have_last && g.last_work == work && g.last_tick + 1u == tick;
    const uint32_t prev_f32c = continuous ? g.last_f32c : 0u;
    if (!continuous) {
        clear_motion_ownership();
        g.scripted_ground = false;
    }

    const bool external_scripted =
        ((post.f32c & kCharFlagScriptedLaunch) != 0u) &&
        ((pre.f32c & kCharFlagScriptedLaunch) == 0u);
    const bool external_scripted_from_prev =
        ((pre.f32c & kCharFlagScriptedLaunch) != 0u) &&
        continuous && ((prev_f32c & kCharFlagScriptedLaunch) == 0u);
    const bool scripted_flag_new =
        external_scripted || external_scripted_from_prev;

    const bool intro_flags =
        ((pre.f32c | post.f32c) & kCharFlagIntroAuto) != 0u;
    const bool pre_ground_state = state_is_ground(pre.state);
    const bool post_ground_state = state_is_ground(post.state);
    if (intro_flags && (pre_ground_state || post_ground_state)) {
        g.scripted_ground = true;
    }

    DecisionInput input{};
    input.pre_state = pre.state;
    input.post_state = post.state;
    input.pre_sf = pre.sf;
    input.post_sf = post.sf;
    input.pre_f32c = pre.f32c;
    input.post_f32c = post.f32c;
    input.held = post.held;
    input.pressed = post.pressed;
    input.char_id = post.char_id;
    input.air_owned_before = g.air_owned;
    input.continuous = continuous;
    input.scripted_flag_new = scripted_flag_new;

    Decision decision = decide_tick(input);

    // A stock roll callback may return to idle/run before Mania's roll
    // friction crosses zero. Internal roll ownership (not any guest offset
    // field) keeps applying the roll step until the Mania speed actually stops
    // or a special/boost/jump/skip transition takes over.
    const bool roll_owned_before = g.mode == MotionMode::Roll && continuous;
    if (roll_owned_before && decision.update == TickUpdate::Ground &&
        !boost_flags_active(post.sf, post.f32c) &&
        !boost_flags_active(pre.sf, pre.f32c) &&
        !scripted_flag_new &&
        ((post.sf | pre.sf) & kStateFlagSkipIntegration) == 0u &&
        ((pre.f32c | post.f32c) & kCharFlagScriptedAuto) == 0u) {
        decision.update = TickUpdate::Roll;
        decision.next_mode = MotionMode::Roll;
        decision.roll_entry = false;
    }
    if (roll_owned_before && decision.update == TickUpdate::AirJump) {
        decision.jump_from_ground = false;
    }

    // If air ownership is continuing, verify the work fields still match the
    // state we published last tick. External collision changes may resync a
    // normal wall hit, while scripted launches hand control back to stock.
    if (decision.update == TickUpdate::AirContinue) {
        const int16_t expected_vx = q16_to_q8(g.vx_q16);
        const int16_t expected_vy = q16_to_q8(g.vy_q16);
        const bool vx_mismatch =
            abs32(static_cast<int32_t>(pre.vx) - expected_vx) > 1;
        const bool vy_mismatch =
            abs32(static_cast<int32_t>(pre.vy) - expected_vy) > 1;
        if (vx_mismatch || vy_mismatch) {
            const bool scripted =
                (pre.f32c & kCharFlagScriptedLaunch) != 0u ||
                boost_flags_active(pre.sf, pre.f32c);
            if (scripted) {
                clear_motion_ownership();
                decision = Decision{};
            } else {
                g.vx_q16 = static_cast<int32_t>(pre.vx) * 256;
                g.vy_q16 = static_cast<int32_t>(pre.vy) * 256;
            }
        }
    }

    if (decision.update == TickUpdate::Ground) {
        if (g.scripted_ground) {
            // Real staged-intro tail: keep stock movement until the ordinary
            // ground state reports complete rest, then resume Mania at rest.
            if (pre_ground_state && post_ground_state && pre.ground == 0) {
                g.scripted_ground = false;
                g.ground_q16 = 0;
                g.control_lock = 0;
                g.mode = MotionMode::None;
            } else {
                clear_motion_ownership();
                decision = Decision{};
            }
        }
        if (decision.update == TickUpdate::Ground) {
            const bool use_carried =
                continuous && pre_ground_state &&
                (g.mode == MotionMode::Ground || g.mode == MotionMode::Roll);
            if (use_carried) {
                const int16_t expected = q16_to_q8(g.ground_q16);
                if (abs32(static_cast<int32_t>(pre.ground) - expected) > 1) {
                    // Collision/special changed the carried speed: resync from
                    // the current pre-callback speed and run one Mania step.
                    g.ground_q16 = static_cast<int32_t>(pre.ground) * 256;
                    g.control_lock = 0;
                }
            } else {
                // Fresh ordinary ground entry (including after a special state
                // or collision): resume promptly from the current speed. Using
                // pre.ground avoids applying both the stock callback's step and
                // this Mania step on the same tick.
                g.ground_q16 = static_cast<int32_t>(pre.ground) * 256;
                g.control_lock = 0;
            }
        }
    } else if (decision.update == TickUpdate::Roll ||
               decision.update == TickUpdate::AirJump) {
        const bool pre_ground_or_roll =
            pre_ground_state || state_is_roll(pre.state);
        const bool use_carried = continuous && pre_ground_or_roll &&
                                 (g.mode == MotionMode::Ground ||
                                  g.mode == MotionMode::Roll);
        if (use_carried) {
            const int16_t expected = q16_to_q8(g.ground_q16);
            if (abs32(static_cast<int32_t>(pre.ground) - expected) > 1) {
                g.ground_q16 = static_cast<int32_t>(pre.ground) * 256;
                g.control_lock = 0;
            }
        } else {
            g.ground_q16 = static_cast<int32_t>(pre.ground) * 256;
            g.control_lock = 0;
        }
    }

    // While the intro latch is armed, never start another Mania-owned mode.
    // If the player leaves ordinary ground during a stale tail, release it.
    if (g.scripted_ground && decision.update != TickUpdate::Ground) {
        if (decision.update != TickUpdate::None) {
            clear_motion_ownership();
            decision = Decision{};
        }
        if (!intro_flags && !post_ground_state) {
            g.scripted_ground = false;
        }
    }

    int16_t sin_q12 = 0, cos_q12 = 0;
    const uint16_t held = post.held;

    switch (decision.update) {
        case TickUpdate::Ground: {
            read_trig(pre.angle, &sin_q12, &cos_q12);
            g.vy_q16 = 0;
            g.vx_q16 = 0;
            g.air_owned = false;
            g.jump_cap_active = false;
            if (decision.roll_entry) {
                // Ground update runs before the roll action on entry.
                ground_step(g, held, pre.angle, sin_q8_from_q12(sin_q12));
                publish_ground(work);
                apply_patch(work, kSfGroundMask, kSfGroundValue, false, 0);
                g.mode = MotionMode::Roll;
            } else {
                ground_step(g, held, pre.angle, sin_q8_from_q12(sin_q12));
                publish_ground(work);
                apply_patch(work, kSfGroundMask, kSfGroundValue, false, 0);
                g.mode = MotionMode::Ground;
            }
            break;
        }
        case TickUpdate::Roll: {
            read_trig(pre.angle, &sin_q12, &cos_q12);
            g.vx_q16 = 0;
            g.vy_q16 = 0;
            g.air_owned = false;
            g.jump_cap_active = false;
            const bool exited = roll_step(g, held, sin_q8_from_q12(sin_q12));
            publish_ground(work);
            apply_patch(work, kSfGroundMask, kSfGroundValue, false, 0);
            g.mode = exited ? MotionMode::Ground : MotionMode::Roll;
            break;
        }
        case TickUpdate::AirJump: {
            const bool from_roll =
                state_is_roll(pre.state) || g.mode == MotionMode::Roll;
            if (!from_roll) {
                read_trig(pre.angle, &sin_q12, &cos_q12);
                ground_step(g, held, pre.angle, sin_q8_from_q12(sin_q12));
            } else {
                // Jumping out of a roll: roll deceleration runs first.
                read_trig(pre.angle, &sin_q12, &cos_q12);
                (void)roll_step(g, held, sin_q8_from_q12(sin_q12));
            }
            const JumpVelocity jump =
                jump_launch(g.ground_q16, sin_q12, cos_q12);
            g.vx_q16 = jump.vx_q16;
            g.vy_q16 = jump.vy_q16;
            g.air_owned = true;
            g.jump_cap_active = true;
            g.mode = MotionMode::Air;
            w16(work + 0x34u, q16_to_q8(g.ground_q16));
            w16(work + 0x2eu, q16_to_q8(g.vx_q16));
            w16(work + 0x30u, q16_to_q8(g.vy_q16));
            zero_raw_inputs(work);
            apply_patch(work, kSfJumpMask, kSfJumpValue, false, 0);
            break;
        }
        case TickUpdate::AirFall: {
            // Ordinary ground/roll -> air transition with no jump or scripted
            // launch flags: convert ground speed to tangent velocity exactly as
            // Mania's ledge walk-off does, apply gravity for this tick, and
            // own subsequent air control.
            const bool pre_ground_or_roll =
                pre_ground_state || state_is_roll(pre.state);
            const bool use_carried = continuous && pre_ground_or_roll &&
                                     (g.mode == MotionMode::Ground ||
                                      g.mode == MotionMode::Roll);
            if (use_carried) {
                const int16_t expected = q16_to_q8(g.ground_q16);
                if (abs32(static_cast<int32_t>(pre.ground) - expected) > 1) {
                    g.ground_q16 = static_cast<int32_t>(pre.ground) * 256;
                    g.control_lock = 0;
                }
            } else {
                g.ground_q16 = static_cast<int32_t>(pre.ground) * 256;
                g.control_lock = 0;
            }
            read_trig(pre.angle, &sin_q12, &cos_q12);
            g.vx_q16 = static_cast<int32_t>(
                asr64(static_cast<int64_t>(g.ground_q16) * cos_q12, 12));
            g.vy_q16 = static_cast<int32_t>(
                asr64(static_cast<int64_t>(g.ground_q16) * sin_q12, 12));
            g.air_owned = true;
            g.jump_cap_active = false;
            g.mode = MotionMode::Air;
            const int32_t publish_vy = g.vy_q16;
            const int32_t terminal_q16 =
                post.terminal > 0 ? static_cast<int32_t>(post.terminal) * 256
                                  : kDefaultTerminal;
            g.vy_q16 += kAirGravity;
            if (g.vy_q16 > terminal_q16) g.vy_q16 = terminal_q16;
            w16(work + 0x34u, q16_to_q8(g.ground_q16));
            w16(work + 0x2eu, q16_to_q8(g.vx_q16));
            w16(work + 0x30u, q16_to_q8(publish_vy));
            zero_raw_inputs(work);
            apply_patch(work, kSfAirMask, kSfAirValue, true,
                        static_cast<int16_t>(kAirGravity / 256));
            break;
        }
        case TickUpdate::AirContinue: {
            if (((pre.sf | post.sf) & kStateFlagSkipIntegration) != 0u) {
                clear_motion_ownership();
                decision = Decision{};
                break;
            }
            const int32_t start_vy = g.vy_q16;
            air_friction(g, held);
            const int32_t terminal_q16 =
                post.terminal > 0 ? static_cast<int32_t>(post.terminal) * 256
                                  : kDefaultTerminal;
            const AirGravityResult gravity =
                air_gravity(g, held, terminal_q16);
            w16(work + 0x34u, q16_to_q8(g.ground_q16));
            w16(work + 0x2eu, q16_to_q8(g.vx_q16));
            if (gravity.clamped) {
                // Integration must not add gravity again on the clamp tick.
                w16(work + 0x30u, q16_to_q8(-kJumpCap));
                zero_raw_inputs(work);
                apply_patch(work, kSfAirMask, kSfAirClampValue, false, 0);
            } else {
                // Publish the pre-gravity vertical velocity; 0x020694B0 adds
                // the temporary 56 Q8 gravity exactly once.
                w16(work + 0x30u, q16_to_q8(start_vy));
                zero_raw_inputs(work);
                apply_patch(work, kSfAirMask, kSfAirValue, true,
                            static_cast<int16_t>(kAirGravity / 256));
            }
            g.air_owned = true;
            g.mode = MotionMode::Air;
            break;
        }
        case TickUpdate::AirLanding: {
            const int32_t landing =
                landing_speed_q16(g.vx_q16, g.vy_q16, pre.angle);
            g.ground_q16 = landing;
            g.vx_q16 = 0;
            g.vy_q16 = 0;
            g.control_lock = 0;
            g.air_owned = false;
            g.jump_cap_active = false;
            g.mode = MotionMode::Ground;
            publish_ground(work);
            apply_patch(work, kSfGroundMask, kSfGroundValue, false, 0);
            break;
        }
        case TickUpdate::None:
        default:
            clear_motion_ownership();
            g.mode = MotionMode::None;
            break;
    }

    g.have_last = true;
    g.last_work = work;
    g.last_tick = tick;
    g.last_f32c = post.f32c;
    g.last_held = held;
}

extern "C" void nds_sonic_mania_integrate_after(uint32_t work) {
    if (!mana_style()) {
        handle_disabled_mode();
        return;
    }
    if (g.patch_valid && (work == g.patch_work || !valid_work_pointer(work))) {
        restore_patch();
    }
}
