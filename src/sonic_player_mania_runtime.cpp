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
#include "sonic_player_mania_dropdash.h"
#include "sonic_player_mania_spindash.h"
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
uint16_t jump_mask() { return sonic_mania::drop_jump_mask(g_sonic_pc.trick_button_jumps != 0); }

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

struct DryGripRelease {
    bool pending = false;
    uint32_t work = 0;
    uint64_t tick = 0;
    int32_t ground = 0;
    bool roll = false;
};

struct TangentCorrection {
    uint32_t work = 0;
    int16_t dx = 0, dy = 0;
};

struct RuntimeState : MotionState {
    DropDash drop{};
    SpinCharge spin_charge{};
    DryGripRelease grip{};
    TangentCorrection tangent_correction{};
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

    // Retain the sub-Q8 part of each ordinary dry ground displacement across
    // contiguous movement only. Native collisions/platforms can change X/Y.
    bool tangent_valid = false;
    uint32_t tangent_work = 0, tangent_x = 0, tangent_y = 0;
    int32_t rem_x = 0, rem_y = 0;
    bool pending_valid = false;
    Snapshot pending{};
    // Captured immediately before Rush's own water check (it zeros VY
    // on entry). Paired with its return, not guessed from a stage or Y.
    ContactSurface surface = ContactSurface::Floor;
    bool stock_fall_candidate = false;
    int16_t stock_fall_vy = 0;
    bool water_pending = false;
    bool water_catches_fall = false;
    Snapshot water_before{};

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
    g.drop.reset();
    g.tangent_valid = false;
    g.surface = ContactSurface::Floor;
    g.air_owned = false;
    g.jump_cap_active = false;
    g.control_lock = 0;
    g.mode = MotionMode::None;
}

void handle_disabled_mode() {
    if (g.have_last || g.pending_valid || g.patch_valid)
        sonic_mania_reset_for_style_change();
}

void read_trig(uint8_t angle, int16_t* sin_q12, int16_t* cos_q12) {
    *sin_q12 = static_cast<int16_t>(mania_sine_q8(angle) * 16);
    *cos_q12 = static_cast<int16_t>(mania_sine_q8(static_cast<uint8_t>(angle + 64)) * 16);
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

void publish_ground(uint32_t work, bool wet) {
    g.tangent_correction = {};
    const int16_t speed = q16_to_q8(g.ground_q16);
    w16(work + 0x34u, speed);
    w16(work + 0x2eu, 0);
    w16(work + 0x30u, 0);
    zero_raw_inputs(work);
    // Preserve the water bridge, nonstandard gravity and scripted integrators.
    if (wet || r8(work + 5u) != 0 || (r16(work + 0x62u) & 15u)) {
        g.tangent_valid = false;
        return;
    }
    const uint8_t a = r8(work + 1u);
    const uint32_t pos_x = r32(work + 0x10u), pos_y = r32(work + 0x14u);
    if (!g.tangent_valid || g.tangent_work != work) g.rem_x = g.rem_y = 0;
    if (pos_x != g.tangent_x) g.rem_x = 0;
    if (pos_y != g.tangent_y) g.rem_y = 0;
    const uint32_t trig = kTrigTable + static_cast<uint32_t>(a) * 64u;
    auto component = [&](int q8, int q12, int32_t& rem, int16_t& correction,
                         uint32_t field) {
        const int32_t mag = static_cast<int32_t>(asr64(
            static_cast<int64_t>(abs32(g.ground_q16)) * q8, 8));
        const int32_t v = (g.ground_q16 < 0 ? -mag : mag) + rem;
        const int16_t delta = q16_to_q8(v);
        rem = v - static_cast<int32_t>(delta) * 256;
        const int32_t native = asr32(static_cast<int32_t>(speed) * q12, 12);
        correction = static_cast<int16_t>(delta - native);
        if (correction) w16(work + field, correction);
        return delta;
    };
    // 0x0206968c projects native ground speed with the Rush Q12 table;
    // +36/+38 are one-tick movement additions cleared by that integrator.
    // Supply only the rounding difference, not a teleport or another force.
    auto& correction = g.tangent_correction;
    correction.work = work;
    g.tangent_x = pos_x + component(mania_sine_q8(static_cast<uint8_t>(a + 64)),
                                    rs16(trig + 2), g.rem_x, correction.dx, 0x36);
    g.tangent_y = pos_y + component(mania_sine_q8(a), rs16(trig), g.rem_y, correction.dy, 0x38);
    g.tangent_work = work;
    g.tangent_valid = true;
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

void sonic_mania_reset_for_style_change() {
    // The menu can change the option more than once between guest ticks.
    // Settle only our temporary integration fields; position and momentum
    // already earned under either movement style stay with the player.
    restore_patch();
    const auto correction = g.tangent_correction;
    const uint32_t work = correction.work;
    if ((correction.dx || correction.dy) && valid_work_pointer(work) &&
        work == r32(kPlayerWorkGlobalAddress)) {
        if (correction.dx && rs16(work + 0x36u) == correction.dx)
            w16(work + 0x36u, 0);
        if (correction.dy && rs16(work + 0x38u) == correction.dy)
            w16(work + 0x38u, 0);
    }
    g = {};
}

void sonic_mania_discard_for_state_load() {
    g = {};
}

#include "sonic_player_mania_grip.inc"

// Only the real player, running ordinary Mania-owned motion, can receive a
// crossing impulse. Current/rail/boost/scripted movement stays with Rush.
static bool water_safe(const Snapshot& s) {
    return g.have_last && g.last_work == s.work && s.tick >= g.last_tick &&
        s.tick - g.last_tick <= 1 && s.char_id <= 1 && s.slot == 0 &&
        !g.scripted_ground && state_is_ordinary(s.state) &&
        !boost_flags_active(s.sf, s.f32c) &&
        !(s.f32c & kCharFlagScriptedAuto) && !(s.sf & kStateFlagSkipIntegration);
}

extern "C" void nds_sonic_mania_water_before(uint32_t work) {
    g.water_pending = false;
    if (!mana_style() || !g.have_last ||
        (g.mode == MotionMode::None && !g.stock_fall_candidate) ||
        g.last_work != work || !valid_work_pointer(work) ||
        work != r32(kPlayerWorkGlobalAddress)) return;
    const Snapshot s = capture(work, sonic_mania_platform::tick());
    if (!water_safe(s)) return;
    const bool owned = g.mode != MotionMode::None &&
        (!state_is_air(s.state) || g.air_owned);
    // Water Palace's opening ramp leaves the launch flag latched long after
    // the arc starts falling under ordinary gravity. Do not alter its launch,
    // but do not carry the stock "zero VY" into that free fall's water entry.
    g.water_catches_fall = !owned && !(s.f32c & kCharFlagInWater) &&
        g.stock_fall_candidate && state_is_air(s.state) && s.vy == g.stock_fall_vy;
    if (owned || g.water_catches_fall) {
        g.water_before = s;
        g.water_pending = true;
    }
}

extern "C" void nds_sonic_mania_water_after(uint32_t work) {
    if (!g.water_pending) return;
    const Snapshot s = g.water_before;
    g.water_pending = false;
    if (!mana_style() || work != s.work || work != r32(kPlayerWorkGlobalAddress) ||
        s.tick != sonic_mania_platform::tick()) return;
    // Same medium is the common path; no rewrites or second full snapshot.
    if (!((s.f32c ^ r32(work + 0x32cu)) & kCharFlagInWater)) return;
    const Snapshot after = capture(work, s.tick);
    if (!water_safe(after) || s.state != after.state) return;

    // Carry fractions from our last publication, except when the game
    // changed that component (collision, ground projection, etc.).
    auto velocity = [](int16_t actual, int32_t carried) {
        return q16_to_q8(carried) == actual ? carried : static_cast<int32_t>(actual) * 256;
    };
    if (after.f32c & kCharFlagInWater) {
        if (g.water_catches_fall) {
            g.vx_q16 = static_cast<int32_t>(s.vx) * 256;
            g.vy_q16 = static_cast<int32_t>(s.vy) * 256;
            g.ground_q16 = static_cast<int32_t>(s.ground) * 256;
            g.air_owned = true;
            g.jump_cap_active = false;
            g.mode = MotionMode::Air;
        }
        g.vx_q16 = asr32(velocity(s.vx, g.vx_q16), 1);
        g.vy_q16 = asr32(velocity(s.vy, g.vy_q16), 2);
        w16(work + 0x2eu, q16_to_q8(g.vx_q16));
        w16(work + 0x30u, q16_to_q8(g.vy_q16));
        // The reference halves ground speed only in floor collision mode;
        // ordinary airborne movement also uses floor mode.
        if (state_is_air(s.state) ||
            contact_surface_step(g.surface, s.angle) == ContactSurface::Floor) {
            g.ground_q16 = asr32(velocity(s.ground, g.ground_q16), 1);
            w16(work + 0x34u, q16_to_q8(g.ground_q16));
        }
    } else {
        const int32_t vy = velocity(s.vy, g.vy_q16);
        if (vy != 0 && vy >= -0x40000) {
            g.vy_q16 = vy * 2;
            if (g.vy_q16 > kMaxGuestSpeed) g.vy_q16 = kMaxGuestSpeed;
            w16(work + 0x30u, q16_to_q8(g.vy_q16));
        }
    }
}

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
        g.spin_charge = {};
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
    const uint16_t jump_mask = sonic_mania_platform::jump_mask();
    input.jump_mask = jump_mask;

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
    const bool wet = (post.f32c & kCharFlagInWater) != 0;
    const Tuning& tune = wet ? kWet : kDry;
    const bool drop_owned = pre.slot == 0 && post.slot == 0 &&
        pre.char_id == post.char_id && post.char_id <= 1 &&
        !((pre.f32c | post.f32c) & (kCharFlagScriptedLaunch | kCharFlagScriptedAuto | kCharFlagBoostMask)) &&
        !((pre.sf | post.sf) & (kStateFlagBoost | kStateFlagSkipIntegration));
    if (!drop_owned || (decision.update != TickUpdate::AirContinue &&
        decision.update != TickUpdate::AirJump && decision.update != TickUpdate::AirLanding)) g.drop.reset();
    const bool on_floor = wet || contact_surface_step(g.surface, pre.angle) == ContactSurface::Floor;

    if (decision.update != TickUpdate::Ground && decision.update != TickUpdate::Roll &&
        decision.update != TickUpdate::AirLanding) g.tangent_valid = false;
    if (!apply_dry_wall_release(pre, post, decision)) switch (decision.update) {
        case TickUpdate::Ground: {
            read_trig(pre.angle, &sin_q12, &cos_q12);
            g.vy_q16 = 0;
            g.vx_q16 = 0;
            g.air_owned = false;
            g.jump_cap_active = false;
            if (decision.roll_entry) {
                // Ground update runs before the roll action on entry.
                ground_step(g, held, pre.angle, sin_q8_from_q12(sin_q12), tune);
                publish_ground(work, wet);
                apply_patch(work, kSfGroundMask, kSfGroundValue, false, 0);
                g.mode = MotionMode::Roll;
            } else {
                ground_step(g, held, pre.angle, sin_q8_from_q12(sin_q12), tune);
                publish_ground(work, wet);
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
            const bool exited = roll_step(g, held, sin_q8_from_q12(sin_q12), tune, on_floor);
            publish_ground(work, wet);
            apply_patch(work, kSfGroundMask, kSfGroundValue, false, 0);
            g.mode = exited ? MotionMode::Ground : MotionMode::Roll;
            break;
        }
        case TickUpdate::AirJump: {
            if (drop_owned && (post.pressed & jump_mask)) g.drop.jumped();
            const bool from_roll =
                state_is_roll(pre.state) || g.mode == MotionMode::Roll;
            if (!from_roll) {
                read_trig(pre.angle, &sin_q12, &cos_q12);
                ground_step(g, held, pre.angle, sin_q8_from_q12(sin_q12), tune);
            } else {
                // Jumping out of a roll: roll deceleration runs first.
                read_trig(pre.angle, &sin_q12, &cos_q12);
                (void)roll_step(g, held, sin_q8_from_q12(sin_q12), tune, on_floor);
            }
            const JumpVelocity jump =
                jump_launch(g.ground_q16, sin_q12, cos_q12, tune);
            g.vx_q16 = jump.vx_q16;
            g.vy_q16 = jump.vy_q16;
            if (!wet) g.ground_q16 = g.vx_q16;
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
            if (!wet) g.vy_q16 = ledge_vertical(g.vy_q16);
            const int32_t publish_vy = g.vy_q16;
            g.vy_q16 += tune.gravity;
            if (g.vy_q16 > kMaxGuestSpeed) g.vy_q16 = kMaxGuestSpeed;
            if (!wet) g.ground_q16 = g.vx_q16;
            const bool direct = wet || (post.terminal > 0 && q16_to_q8(g.vy_q16) > post.terminal);
            w16(work + 0x34u, q16_to_q8(g.ground_q16));
            w16(work + 0x2eu, q16_to_q8(g.vx_q16));
            w16(work + 0x30u, q16_to_q8(direct ? g.vy_q16 : publish_vy));
            zero_raw_inputs(work);
            apply_patch(work, kSfAirMask, direct ? kSfAirClampValue : kSfAirValue,
                        !direct, static_cast<int16_t>(tune.gravity / 256));
            break;
        }
        case TickUpdate::AirContinue: {
            if (((pre.sf | post.sf) & kStateFlagSkipIntegration) != 0u) {
                clear_motion_ownership();
                decision = Decision{};
                break;
            }
            if (g.drop.cancel_on_release((held & jump_mask) != 0)) {
                // The charged -> ordinary-air transition spends this tick
                // travelling with its previous velocity, without new forces.
                if (!wet) g.ground_q16 = g.vx_q16;
                w16(work+0x34u, q16_to_q8(g.ground_q16));
                w16(work+0x2eu, q16_to_q8(g.vx_q16));
                w16(work+0x30u, q16_to_q8(g.vy_q16));
                zero_raw_inputs(work);
                apply_patch(work,kSfAirMask,kSfAirClampValue,false,0);
                break;
            }
            const int32_t start_vy = g.vy_q16;
            air_friction(g, held, tune);
            const AirGravityResult gravity = air_gravity(g, held, kMaxGuestSpeed, tune, jump_mask);
            g.drop.after_air_step((post.pressed & jump_mask) != 0, (held & jump_mask) != 0,
                                  g.vy_q16, tune.jump_cap);
            if (!wet) g.ground_q16 = g.vx_q16;
            w16(work + 0x34u, q16_to_q8(g.ground_q16));
            w16(work + 0x2eu, q16_to_q8(g.vx_q16));
            if (gravity.clamped || wet || (post.terminal > 0 && q16_to_q8(gravity.vy_q16) > post.terminal)) {
                // Water uses the final value: do not apply Rush gravity or
                // its stock terminal cap on top of the Mania update.
                w16(work + 0x30u, q16_to_q8(gravity.vy_q16));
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
            const bool drop = g.drop.routed && post.state == kStateRoll;
            // RSDK touchdown sets velocity.x AND groundVel to the projected
            // landing speed before the charged ground action runs.
            g.ground_q16 = drop ? drop_release_velocity(landing,landing,pre.angle,g.drop.left) : landing;
            g.drop.reset();
            g.vx_q16 = 0;
            g.vy_q16 = 0;
            g.control_lock = 0;
            g.air_owned = false;
            g.jump_cap_active = false;
            g.mode = drop ? MotionMode::Roll : MotionMode::Ground;
            publish_ground(work, wet);
            apply_patch(work, kSfGroundMask, kSfGroundValue, false, 0);
            break;
        }
        case TickUpdate::None:
        default:
            clear_motion_ownership();
            g.mode = MotionMode::None;
            break;
    }

    // Let Rush own the native crouch/charge animation, dust, audio and its
    // independent boost/trick actions. Only an observed charge -> roll can
    // supply Mania's released ground speed.
    const bool new_charge = pre.state == kSpinCrouchState && post.state == kSpinChargeState;
    const bool spin_ok = (continuous || new_charge) && pre.slot == 0 && post.slot == 0 &&
        pre.char_id == post.char_id && !g.scripted_ground && !scripted_flag_new &&
        (pre.sf & post.sf & kStateFlagGrounded) &&
        !((pre.sf | post.sf) & (kStateFlagSkipIntegration | kStateFlagBoost)) &&
        !((pre.f32c | post.f32c) & (kCharFlagScriptedAuto | kCharFlagBoostMask |
                                     kCharFlagScriptedLaunch));
    const auto launch = g.spin_charge.step(spin_ok, work, post.char_id, tick,
        pre.state, post.state, post.held, post.pressed, post.ground);
    if (launch) {
        g.ground_q16 = launch;
        g.mode = MotionMode::Roll;
        g.air_owned = false;
        g.jump_cap_active = false;
        g.control_lock = 0;
        publish_ground(work, wet);
        apply_patch(work, kSfGroundMask, kSfGroundValue, false, 0);
    }

    // Only the returning, unassisted part of a stock ramp arc may hand
    // off on an actual water edge. Confirm that the native integrator
    // advanced downward speed by exactly the supplied gravity afterward.
    g.stock_fall_candidate = decision.update == TickUpdate::None &&
        continuous && !scripted_flag_new && state_is_air(pre.state) &&
        state_is_air(post.state) && post.vy > 0 && post.gravity > 0 &&
        (post.sf & (kStateFlagGrounded | kStateFlagGravity |
                    kStateFlagSkipIntegration)) == kStateFlagGravity &&
        (post.f32c & kCharFlagScriptedLaunch) &&
        !boost_flags_active(post.sf, post.f32c) &&
        !(post.f32c & kCharFlagScriptedAuto);
    if (g.stock_fall_candidate) {
        int32_t vy = static_cast<int32_t>(post.vy) + post.gravity;
        if (post.terminal > 0 && vy > post.terminal) vy = post.terminal;
        g.stock_fall_vy = static_cast<int16_t>(vy > 32767 ? 32767 : vy);
    }
    if (g.mode == MotionMode::Ground || g.mode == MotionMode::Roll)
        g.surface = contact_surface_step(g.surface, post.angle);
    else
        g.surface = ContactSurface::Floor;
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
    // Native integration consumed the one-tick correction. Do not touch it
    // on a later style change, even if a native value happens to match.
    if (g.tangent_correction.work == work) g.tangent_correction = {};
}

#include "sonic_player_drop_bridge.inl"
#include "sonic_player_mania_drop_visual.inc"
