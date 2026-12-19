// SPDX-License-Identifier: GPL-3.0-or-later
// Included next to the runtime bridge so it can use the same tick/owner snapshot.
#include "sonic_player_mania_grip.h"

extern "C" uint32_t nds_sonic_mania_grip_gate(uint32_t work, uint32_t native_abs) {
    // The wall check is shared by other callbacks too. Leave both the original
    // register and all player fields alone unless we own this ordinary tick.
    if (!mana_style() || !g.pending_valid || !g.have_last || g.scripted_ground ||
        g.last_work != work || g.pending.work != work || !valid_work_pointer(work) ||
        work != r32(kPlayerWorkGlobalAddress)) return native_abs;
    const Snapshot& s = g.pending;
    const uint64_t now = sonic_mania_platform::tick();
    if (s.tick != now || g.last_tick + 1 != now ||
        (g.mode != MotionMode::Ground && g.mode != MotionMode::Roll) ||
        (!state_is_ground(s.state) && !state_is_roll(s.state)) ||
        s.state != r32(work + 0x68u) || s.char_id > 1 || s.slot != 0 ||
        r8(work + 5u) != 0 || (r16(work + 0x62u) & 15u)) return native_abs;
    const uint32_t current = r32(work + 0x32cu), sf = r32(work + 0x58u);
    if ((s.f32c | current) & (kCharFlagInWater | kCharFlagBoostMask |
                               kCharFlagScriptedAuto | kCharFlagScriptedLaunch) ||
        ((s.sf | sf) & (kStateFlagSkipIntegration | kStateFlagBoost)) ||
        !(s.sf & kStateFlagGrounded) || !(sf & kStateFlagGrounded)) return native_abs;
    const uint8_t a = r8(work + 1u);
    // Genuine terrain loss, stage-specific immunity and normal angle gates
    // execute first in Rush. The branch here uses the *post-step* Mania Q16
    // speed, not the rounded Q8 speed or Rush's uncorrected callback value.
    if (a != s.angle || a < 0x40 || a > 0xc0) return native_abs;
    const bool floor = contact_surface_step(g.surface, a) == ContactSurface::Floor;
    if (floor) return 0x1e0u; // Mania does not detach a floor contact on speed alone.
    MotionState next = g;
    if (abs32(static_cast<int32_t>(s.ground) - q16_to_q8(next.ground_q16)) > 1) {
        next.ground_q16 = static_cast<int32_t>(s.ground) * 256;
        next.control_lock = 0;
    }
    const uint16_t held = r16(work + 0x420u);
    const bool rolling = state_is_roll(s.state) || g.mode == MotionMode::Roll;
    if (rolling) (void)roll_step(next, held, mania_sine_q8(a), kDry, false);
    else ground_step(next, held, a, mania_sine_q8(a), kDry);
    const bool release = abs32(next.ground_q16) < 2 * 65536;
    g.grip = {release, work, now, next.ground_q16, rolling};
    // This is just the last operand for CMP r1,#0x1e0. The only consumer is
    // the native branch; no fake speed gets stored in the player.
    return release ? 0u : 0x1e0u;
}

namespace {
bool apply_dry_wall_release(const Snapshot& pre, const Snapshot& post, const Decision& d) {
    if (!g.grip.pending) return false;
    const DryGripRelease edge = g.grip;
    g.grip.pending = false;
    if (edge.work != pre.work || edge.tick != pre.tick ||
        (d.update != TickUpdate::AirFall && d.update != TickUpdate::AirJump) ||
        post.state != kStateAir || ((pre.f32c | post.f32c) & kCharFlagInWater)) return false;
    // Rush already performed all native air-state, action and collision setup.
    // Publish only the ordinary velocity for the transition. Ground state's
    // no-jump release has no gravity until the next tick; Roll enters its air
    // gravity on this tick. A simultaneous standing jump starts level after
    // the wall release has reset Mania's collision orientation.
    const bool jump = !edge.roll && (post.pressed & sonic_mania_platform::jump_mask());
    if (jump) {
        g.drop.jumped();
        g.vx_q16 = edge.ground;
        g.vy_q16 = -kDry.jump_force;
    } else {
        const uint8_t a = pre.angle;
        g.vx_q16 = static_cast<int32_t>(asr64(static_cast<int64_t>(edge.ground) *
                               mania_sine_q8(static_cast<uint8_t>(a + 64)), 8));
        g.vy_q16 = static_cast<int32_t>(asr64(static_cast<int64_t>(edge.ground) *
                               mania_sine_q8(a), 8)) + (edge.roll ? kDry.gravity : 0);
    }
    g.ground_q16 = g.vx_q16;
    g.air_owned = true;
    g.mode = MotionMode::Air;
    g.jump_cap_active = jump;
    g.control_lock = 0;
    w16(pre.work + 0x2eu, q16_to_q8(g.vx_q16));
    w16(pre.work + 0x30u, q16_to_q8(g.vy_q16));
    w16(pre.work + 0x34u, q16_to_q8(g.ground_q16));
    zero_raw_inputs(pre.work);
    apply_patch(pre.work, kSfAirMask, kSfAirClampValue, false, 0);
    return true;
}
} // namespace

namespace {
enum class OrdinaryDown { Native, Walk, Crouch, Roll };
OrdinaryDown dry_down_action(uint32_t work, uint32_t held) {
    if (!mana_style() || !(held & 0x80u) || !g.pending_valid || !g.have_last ||
        g.mode != MotionMode::Ground || g.scripted_ground || g.last_work != work ||
        g.pending.work != work || !valid_work_pointer(work) || work != r32(kPlayerWorkGlobalAddress))
        return OrdinaryDown::Native;
    const Snapshot& s = g.pending;
    const uint64_t t = sonic_mania_platform::tick();
    const uint16_t jump_mask = sonic_mania_platform::jump_mask();
    if (s.tick != t || g.last_tick + 1 != t || !state_is_ground(s.state) ||
        s.char_id > 1 || s.slot != 0 || r32(work + 0x68u) != s.state ||
        r32(work + 0x33cu) != 0x0234bdacu || r8(work + 5u) || (r16(work + 0x62u) & 15u) ||
        ((s.pressed | r16(work + 0x422u)) & jump_mask))
        return OrdinaryDown::Native;
    const uint32_t flags = r32(work + 0x32cu), sf = r32(work + 0x58u);
    if (((s.f32c | flags) & (kCharFlagInWater | kCharFlagBoostMask |
                             kCharFlagScriptedAuto | kCharFlagScriptedLaunch)) ||
        ((s.sf | sf) & (kStateFlagSkipIntegration | kStateFlagBoost)) ||
        !(s.sf & kStateFlagGrounded) || !(sf & kStateFlagGrounded)) return OrdinaryDown::Native;
    const uint8_t angle = r8(work + 1u);
    if (angle != s.angle) return OrdinaryDown::Native;
    MotionState next = g;
    if (abs32(static_cast<int32_t>(s.ground) - q16_to_q8(next.ground_q16)) > 1) {
        next.ground_q16 = static_cast<int32_t>(s.ground) * 256;
        next.control_lock = 0;
    }
    ground_step(next, static_cast<uint16_t>(held), angle, mania_sine_q8(angle), kDry);
    if (next.ground_q16) {
        const bool no_steer = !(held & (kHeldLeft | kHeldRight));
        return no_steer && abs32(next.ground_q16) >= 0x8800 ? OrdinaryDown::Roll : OrdinaryDown::Walk;
    }
    const bool level = angle < 0x20 || angle > 0xe0;
    return level && contact_surface_step(g.surface, angle) == ContactSurface::Floor ?
        OrdinaryDown::Crouch : OrdinaryDown::Walk;
}
} // namespace

extern "C" uint32_t nds_sonic_mania_roll_down(uint32_t work, uint32_t held) {
    // This register is consumed solely by the ordinary action's ANDS #Down.
    // Do not mask the underlying held input, jumppress, or stock action slot.
    return dry_down_action(work, held) == OrdinaryDown::Walk ? held & ~0x80u : held;
}

extern "C" uint32_t nds_sonic_mania_roll_selector(uint32_t work, uint32_t native_speed) {
    // If the preceding selector accepted Down, tell the stock action which of
    // its two real transitions to execute. r2 is only a comparison operand;
    // ground speed in player work is left entirely intact.
    if (!mana_style() || !valid_work_pointer(work) || work != r32(kPlayerWorkGlobalAddress))
        return native_speed;
    switch (dry_down_action(work, r16(work + 0x420u))) {
        case OrdinaryDown::Crouch: return 0u;
        case OrdinaryDown::Roll: return 0x81u;
        default: return native_speed;
    }
}
