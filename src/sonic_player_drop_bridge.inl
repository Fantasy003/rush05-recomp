// SPDX-License-Identifier: GPL-3.0-or-later
// Included once by sonic_player_mania_runtime.cpp after the bridge definitions.
// This site runs AFTER native touchdown cleanup. Only substitute the final
// idle/run selector; the genuine roll initializer owns animation and hitbox.
extern "C" uint32_t nds_sonic_mania_drop_landing(uint32_t work, uint32_t native) {
    if (native != sonic_mania::kOrdinaryLandingInit || !mana_style() ||
        !g.drop.ready() || g.drop.routed || !g.pending_valid || !g.have_last ||
        !g.air_owned || g.mode != sonic_mania::MotionMode::Air) return native;
    const Snapshot& p = g.pending;
    if (!sonic_trace_model::valid_work_pointer(work) || work != p.work ||
        work != g.last_work || r32(sonic_trace_model::kPlayerWorkGlobalAddress) != work ||
        p.tick != sonic_mania_platform::tick() || p.tick != g.last_tick + 1 ||
        p.state != sonic_mania::kStateAir || r32(work+0x68u) != p.state ||
        p.slot != 0 || p.char_id > 1 || !(p.sf & sonic_mania::kStateFlagGrounded) ||
        ((p.sf | r32(work+0x58u)) & (sonic_mania::kStateFlagBoost | sonic_mania::kStateFlagSkipIntegration)) ||
        ((p.f32c | r32(work+0x32cu)) & (sonic_mania::kCharFlagBoostMask |
             sonic_mania::kCharFlagScriptedLaunch | sonic_mania::kCharFlagScriptedAuto))) return native;
    const uint16_t status = r16(work+0x5cu);
    g.drop.left = sonic_mania::drop_faces_left(r16(work+0x420u), (status & 1u) != 0);
    const auto next = static_cast<uint16_t>((status & ~1u) | (g.drop.left ? 1u : 0u));
    if (status != next) w16(work+0x5cu, static_cast<int16_t>(next));
    g.drop.routed = true;
    return sonic_mania::kOrdinaryRollInit;
}

extern "C" bool nds_sonic_mania_drop_charged(uint32_t work) {
    if (!mana_style() || !g.drop.ready() || g.drop.routed || !g.have_last ||
        !g.air_owned || g.mode != sonic_mania::MotionMode::Air ||
        work != g.last_work || !sonic_trace_model::valid_work_pointer(work) ||
        work != r32(sonic_trace_model::kPlayerWorkGlobalAddress) ||
        sonic_mania_platform::tick() - g.last_tick > 1) return false;
    const auto sf = r32(work+0x58u), flags = r32(work+0x32cu);
    return r8(work+0x324u) <= 1 && r8(work+0x325u) == 0 &&
        r32(work+0x68u) == sonic_mania::kStateAir &&
        !(sf & (sonic_mania::kStateFlagGrounded | sonic_mania::kStateFlagBoost |
                sonic_mania::kStateFlagSkipIntegration)) &&
        !(flags & (sonic_mania::kCharFlagBoostMask | sonic_mania::kCharFlagScriptedLaunch |
                  sonic_mania::kCharFlagScriptedAuto));
}
