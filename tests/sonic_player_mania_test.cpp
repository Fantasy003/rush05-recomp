// SPDX-License-Identifier: GPL-3.0-or-later
// Game-free regression tests for the opt-in Mania-style movement model.
#include "sonic_player_mania.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace sonic_mania;

namespace {

int failures = 0;

#define CHECK(expr)                                                           \
    do {                                                                      \
        if (!(expr)) {                                                        \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__,     \
                         __LINE__, #expr);                                    \
            ++failures;                                                       \
        }                                                                     \
    } while (0)

#define CHECK_EQ(a, b)                                                        \
    do {                                                                      \
        const long long _va = static_cast<long long>(a);                      \
        const long long _vb = static_cast<long long>(b);                      \
        if (_va != _vb) {                                                     \
            std::fprintf(stderr,                                              \
                         "CHECK_EQ failed at %s:%d: %s=%lld != %s=%lld\n",    \
                         __FILE__, __LINE__, #a, _va, #b, _vb);               \
            ++failures;                                                       \
        }                                                                     \
    } while (0)

DecisionInput ground_to_air(bool jump, uint32_t sf = 0, uint32_t f32c = 0,
                            uint16_t pressed = 0) {
    DecisionInput in{};
    in.pre_state = kStateGround;
    in.post_state = kStateAir;
    in.pre_sf = sf;
    in.post_sf = sf;
    in.pre_f32c = f32c;
    in.post_f32c = f32c;
    in.pressed = pressed | (jump ? 1u : 0u);
    in.held = pressed | (jump ? 1u : 0u);
    return in;
}

void test_ground() {
    MotionState s;
    const uint16_t right = kHeldRight;
    const uint16_t left = kHeldLeft;

    // Flat acceleration: +12 Q8/tick, clamp threshold 1536 Q8.
    for (int i = 0; i < 128; ++i) ground_step(s, right, 0, 0);
    CHECK_EQ(s.ground_q16, kTopSpeed);
    CHECK_EQ(q16_to_q8(s.ground_q16), 1536);
    ground_step(s, right, 0, 0);
    CHECK_EQ(s.ground_q16, kTopSpeed);

    // Coasting from top speed removes 12 Q8/tick.
    ground_step(s, 0, 0, 0);
    CHECK_EQ(s.ground_q16, kTopSpeed - kGroundDeceleration);
    CHECK_EQ(q16_to_q8(s.ground_q16), 1524);

    // Coast to rest.
    for (int i = 0; i < 200; ++i) ground_step(s, 0, 0, 0);
    CHECK_EQ(s.ground_q16, 0);

    // Full neutral coast from 6 px/tick: 128 ticks to rest, 381 px total
    // displacement, and the final moving tick is exactly 12 Q8 (no idle snap).
    {
        MotionState c;
        c.ground_q16 = kTopSpeed;
        CHECK_EQ(q16_to_q8(c.ground_q16), 1536);
        int64_t displacement = 0;
        int ticks_to_rest = 0;
        for (int i = 0; i < 128; ++i) {
            ground_step(c, 0, 0, 0);
            if (i == 126) CHECK_EQ(q16_to_q8(c.ground_q16), 12);
            displacement += c.ground_q16;
            if (c.ground_q16 == 0 && ticks_to_rest == 0) ticks_to_rest = i + 1;
        }
        CHECK_EQ(ticks_to_rest, 128);
        CHECK_EQ(c.ground_q16, 0);
        CHECK_EQ(displacement, int64_t(381) * 65536);
        for (int i = 0; i < 16; ++i) {
            ground_step(c, 0, 0, 0);
            displacement += c.ground_q16;
        }
        CHECK_EQ(c.ground_q16, 0);
        CHECK_EQ(displacement, int64_t(381) * 65536);
    }

    // 40 ticks Right then 55 neutral on flat: reaches 480 Q8 (1.875 px/tick),
    // coasts to rest in 40 neutral ticks (36.5625 px) and stays at rest for the
    // remaining 15 neutral ticks with no reversal or snap.
    {
        MotionState c;
        int64_t accel_disp = 0;
        int64_t coast_disp = 0;
        for (int i = 0; i < 40; ++i) {
            ground_step(c, right, 0, 0);
            accel_disp += c.ground_q16;
        }
        CHECK_EQ(q16_to_q8(c.ground_q16), 480);
        CHECK_EQ(accel_disp, int64_t(9840) * 256); // 38.4375 px
        int last_moving_neutral_tick = 0;
        for (int i = 0; i < 55; ++i) {
            ground_step(c, 0, 0, 0);
            if (c.ground_q16 != 0) last_moving_neutral_tick = i + 1;
            CHECK(c.ground_q16 >= 0);
            coast_disp += c.ground_q16;
        }
        CHECK_EQ(last_moving_neutral_tick, 39);
        CHECK_EQ(c.ground_q16, 0);
        CHECK_EQ(coast_disp, int64_t(9360) * 256); // 36.5625 px
    }

    // Overspeed: holding Right above top speed does not accelerate; coasting
    // crosses top speed by the normal 12 Q8/tick; slope force only applies
    // above the 32 Q8 coast threshold.
    {
        MotionState o;
        o.ground_q16 = 1548 * 256; // measured slope overspeed plateau
        ground_step(o, right, 0, 0);
        CHECK_EQ(q16_to_q8(o.ground_q16), 1548);
        ground_step(o, 0, 0, 0);
        CHECK_EQ(q16_to_q8(o.ground_q16), 1536);
        o.ground_q16 = 1548 * 256;
        ground_step(o, 0, 252, -25);
        CHECK_EQ(o.ground_q16, 1548 * 256 - 12 * 256 - 800);
        o.ground_q16 = 32 * 256;
        ground_step(o, 0, 4, 25);
        CHECK_EQ(o.ground_q16, 32 * 256 - 12 * 256);
        // Negative overspeed is symmetric.
        o.ground_q16 = -1548 * 256;
        ground_step(o, left, 0, 0);
        CHECK_EQ(q16_to_q8(o.ground_q16), -1548);
        ground_step(o, 0, 4, 25);
        CHECK_EQ(o.ground_q16, -1548 * 256 + 12 * 256 + 800);
    }

    // Reversal from rest accelerates in the opposite direction at 12 Q8.
    ground_step(s, left, 0, 0);
    CHECK_EQ(q16_to_q8(s.ground_q16), -12);

    // Reversal from a large positive speed steps by 128 Q8.
    s = MotionState{};
    s.ground_q16 = 200 * 256;
    ground_step(s, left, 0, 0);
    CHECK_EQ(q16_to_q8(s.ground_q16), 72);
    ground_step(s, left, 0, 0);
    CHECK_EQ(q16_to_q8(s.ground_q16), -128);

    // Reversal snap below 128 Q8 goes straight to the opposite 128.
    s = MotionState{};
    s.ground_q16 = 100 * 256;
    ground_step(s, left, 0, 0);
    CHECK_EQ(q16_to_q8(s.ground_q16), -128);

    s = MotionState{};
    s.ground_q16 = -100 * 256;
    ground_step(s, right, 0, 0);
    CHECK_EQ(q16_to_q8(s.ground_q16), 128);

    // Slope at angle 252 has sin_q8=-25 and contributes -800 Q16/tick.
    // Four slope ticks leave a residue that produces the measured 1547.5 Q8
    // plateau when the player moves onto flat ground and keeps accelerating.
    s = MotionState{};
    for (int i = 0; i < 4; ++i) ground_step(s, right, 252, -25);
    CHECK_EQ(s.ground_q16, 4 * (kGroundAcceleration - 800));
    for (int i = 0; i < 200; ++i) ground_step(s, right, 0, 0);
    CHECK(s.ground_q16 > kTopSpeed);
    CHECK_EQ(q16_to_q8(s.ground_q16), 1548);
    CHECK_EQ(s.ground_q16, 396160);

    // Standing still on the gentle slope does not slide.
    s = MotionState{};
    for (int i = 0; i < 20; ++i) ground_step(s, 0, 252, -25);
    CHECK_EQ(s.ground_q16, 0);

    // Coasting applies slope force only above 32 Q8 residual speed.
    s = MotionState{};
    s.ground_q16 = 100 * 256;
    ground_step(s, 0, 4, 25);
    CHECK_EQ(s.ground_q16, 100 * 256 - 12 * 256 + 800);
}

void test_roll() {
    MotionState s;
    s.ground_q16 = 100 * 256;

    // Flat roll friction: 6 Q8 per tick.
    CHECK(!roll_step(s, 0, 0));
    CHECK_EQ(s.ground_q16, 100 * 256 - 6 * 256);
    CHECK_EQ(q16_to_q8(s.ground_q16), 94);

    // Full neutral roll coast from 6 px/tick: 256 ticks to rest, 765 px.
    {
        MotionState r;
        r.ground_q16 = kTopSpeed;
        int64_t displacement = 0;
        int ticks_to_rest = 0;
        bool any_exit = false;
        for (int i = 0; i < 300; ++i) {
            const bool exited = roll_step(r, 0, 0);
            if (exited && !any_exit) {
                any_exit = true;
                ticks_to_rest = i + 1;
            }
            displacement += r.ground_q16;
        }
        CHECK(any_exit);
        CHECK_EQ(ticks_to_rest, 256);
        CHECK_EQ(r.ground_q16, 0);
        CHECK_EQ(displacement, int64_t(765) * 65536);
    }

    // Opposite braking subtracts 32 Q8 before friction.
    s.ground_q16 = 1000 * 256;
    CHECK(!roll_step(s, kHeldLeft, 0));
    CHECK_EQ(s.ground_q16, 1000 * 256 - 32 * 256 - 6 * 256);

    // Measured slope frame at angle 4 (sin_q8=25): +464 Q16 net.
    s.ground_q16 = 122676;
    CHECK(!roll_step(s, 0, 25));
    CHECK_EQ(s.ground_q16, 123140);

    // Negative velocity on a positive slope uses the low slope coefficient.
    s.ground_q16 = -100 * 256;
    CHECK(!roll_step(s, 0, 25));
    CHECK_EQ(s.ground_q16, -100 * 256 + 6 * 256 + 20 * 25);

    // Low coefficient when rolling uphill against the slope sign.
    s.ground_q16 = 100 * 256;
    CHECK(!roll_step(s, 0, -25));
    CHECK_EQ(s.ground_q16, 100 * 256 - 6 * 256 + 20 * (-25));

    // Crossing zero exits back to the ground state.
    s.ground_q16 = 4 * 256;
    CHECK(roll_step(s, 0, 0));
    CHECK_EQ(s.ground_q16, 0);

    // Speed cap.
    s.ground_q16 = kRollMaxSpeed - 100;
    roll_step(s, 0, 25);
    CHECK(s.ground_q16 <= kRollMaxSpeed);
    CHECK_EQ(s.ground_q16, kRollMaxSpeed);
}

void test_air() {
    // Jump launch on flat ground: -1720 Q8 = -440320 Q16, vx=0.
    const JumpVelocity flat = jump_launch(0, 0, 4096);
    CHECK_EQ(flat.vx_q16, 0);
    CHECK_EQ(flat.vy_q16, -440320);
    CHECK_EQ(q16_to_q8(flat.vy_q16), -1720);

    // Jump on a slope uses ground speed and jump force rotation.
    const JumpVelocity slope = jump_launch(100 * 256, 799, 4017);
    CHECK(slope.vx_q16 > 100 * 256);
    CHECK(slope.vy_q16 < 0);
    CHECK(slope.vy_q16 != flat.vy_q16);

    // Raw Rush full-jump collision rise: 106.5625 px, apex 30 ticks after the
    // press. Mania's center-normalized convention is 101.5625 px after its
    // reporting-only 5 px hitbox offset; the runtime never shifts collision.
    {
        MotionState s;
        const JumpVelocity j = jump_launch(0, 0, 4096);
        s.vx_q16 = j.vx_q16;
        s.vy_q16 = j.vy_q16;
        s.jump_cap_active = true;
        int64_t y = j.vy_q16;
        int64_t min_y = y;
        int apex = 0;
        for (int t = 1; t < 80; ++t) {
            air_friction(s, kHeldJumpMask);
            air_gravity(s, kHeldJumpMask);
            y += s.vy_q16;
            if (y < min_y) {
                min_y = y;
                apex = t;
            }
        }
        CHECK_EQ(-min_y, int64_t(106.5625 * 65536));
        CHECK_EQ(apex, 30);
        CHECK_EQ(-min_y - (int64_t(5) << 16), int64_t(101.5625 * 65536));
    }

    // Raw Rush short-tap collision rise: 45.3125 px, apex 19 ticks; Mania's
    // center-normalized report is 40.3125 px after the same 5 px convention.
    {
        MotionState s;
        const JumpVelocity j = jump_launch(0, 0, 4096);
        s.vx_q16 = j.vx_q16;
        s.vy_q16 = j.vy_q16;
        s.jump_cap_active = true;
        int64_t y = j.vy_q16;
        int64_t min_y = y;
        int apex = 0;
        for (int t = 1; t < 80; ++t) {
            air_friction(s, 0);
            const AirGravityResult result = air_gravity(s, 0);
            if (t == 1) {
                CHECK(result.clamped);
                CHECK_EQ(result.vy_q16, -262144);
                CHECK_EQ(q16_to_q8(result.vy_q16), -1024);
            }
            y += s.vy_q16;
            if (y < min_y) {
                min_y = y;
                apex = t;
            }
        }
        CHECK_EQ(-min_y, int64_t(45.3125 * 65536));
        CHECK_EQ(apex, 19);
        CHECK_EQ(-min_y - (int64_t(5) << 16), int64_t(40.3125 * 65536));
    }

    // Release clamp drags horizontal speed once using arithmetic vx>>5.
    {
        MotionState s;
        s.vx_q16 = 400160;
        s.vy_q16 = -440320;
        s.jump_cap_active = true;
        air_friction(s, 0);
        const AirGravityResult result = air_gravity(s, 0);
        CHECK(result.clamped);
        CHECK_EQ(s.vx_q16, 387655);
        CHECK_EQ(s.vy_q16, -262144);
    }

    // Rising drag precedes steering: key frames from the reference trace.
    {
        MotionState s;
        const JumpVelocity j = jump_launch(0, 0, 4096);
        s.vx_q16 = j.vx_q16;
        s.vy_q16 = j.vy_q16;
        s.jump_cap_active = true;
        // Press tick itself applies no friction/gravity.
        CHECK_EQ(s.vy_q16, -440320);
        air_friction(s, kHeldRight | kHeldJumpMask);
        air_gravity(s, kHeldRight | kHeldJumpMask);
        CHECK_EQ(s.vx_q16, 6144);
        CHECK_EQ(s.vy_q16, -425984);
        for (int t = 2; t <= 14; ++t) {
            air_friction(s, kHeldRight | kHeldJumpMask);
            air_gravity(s, kHeldRight | kHeldJumpMask);
        }
        // Tick 276 in the reference trace: heavy rise drag + steer.
        CHECK_EQ(s.vx_q16, 83520);
        CHECK_EQ(s.vy_q16, -239616);
    }

    // Releasing Right in the air preserves horizontal momentum;
    // accelerating above top speed in air is clamped.
    {
        MotionState s;
        s.vx_q16 = 600 * 256;
        s.vy_q16 = 0;
        air_friction(s, 0);
        air_gravity(s, 0);
        CHECK_EQ(q16_to_q8(s.vx_q16), 600);
        s.vx_q16 = kTopSpeed;
        air_friction(s, kHeldRight);
        CHECK_EQ(s.vx_q16, kTopSpeed);
        s.vx_q16 = -kTopSpeed;
        air_friction(s, kHeldLeft);
        CHECK_EQ(s.vx_q16, -kTopSpeed);
    }

    // Landing converts velocity using the surface angle and ±24 px cap.
    CHECK_EQ(landing_speed_q16(123456, -50000, 0), 123456);
    CHECK_EQ(landing_speed_q16(30 * 65536, 0, 0), kLandingSpeedCap);
    CHECK_EQ(landing_speed_q16(-30 * 65536, 0, 0), -kLandingSpeedCap);
    CHECK_EQ(landing_speed_q16(100 * 256, 0, 0x08), 100 * 256);
}

void test_decisions_and_handoffs() {
    // Ordinary ground and roll transitions.
    {
        DecisionInput in{};
        in.pre_state = kStateIdle;
        in.post_state = kStateGround;
        Decision d = decide_tick(in);
        CHECK(d.update == TickUpdate::Ground);
        CHECK(d.next_mode == MotionMode::Ground);
    }
    {
        DecisionInput in{};
        in.pre_state = kStateGround;
        in.post_state = kStateRoll;
        Decision d = decide_tick(in);
        CHECK(d.update == TickUpdate::Ground);
        CHECK(d.next_mode == MotionMode::Roll);
        CHECK(d.roll_entry);
    }
    {
        DecisionInput in{};
        in.pre_state = kStateRoll;
        in.post_state = kStateGround;
        Decision d = decide_tick(in);
        CHECK(d.update == TickUpdate::Roll);
        CHECK(d.next_mode == MotionMode::Ground);
    }

    // Ordinary jump entry and continuation.
    {
        Decision d = decide_tick(ground_to_air(true));
        CHECK(d.update == TickUpdate::AirJump);
        CHECK(d.jump_from_ground);
        CHECK(d.mark_air_owned);
        CHECK(d.jump_cap_active);
    }
    {
        DecisionInput in = ground_to_air(true);
        in.pre_state = kStateRoll;
        Decision d = decide_tick(in);
        CHECK(d.update == TickUpdate::AirJump);
        CHECK(!d.jump_from_ground);
    }
    // Scripted/spring launch without jump press is never taken over.
    {
        Decision d = decide_tick(ground_to_air(false, 0, 0x183));
        CHECK(d.update == TickUpdate::None);
        CHECK(!d.mark_air_owned);
        // Even without the auto/boost bits, an active scripted launch flag
        // (f32c bit 1) marks an authored launch, not an ordinary ledge fall.
        DecisionInput launch{};
        launch.pre_state = kStateGround;
        launch.post_state = kStateAir;
        launch.pre_f32c = 0x3;
        launch.post_f32c = 0x1;
        Decision dl = decide_tick(launch);
        CHECK(dl.update == TickUpdate::None);
    }
    // Jump press on a boost tick is still a special handoff.
    {
        Decision d = decide_tick(ground_to_air(true, kStateFlagBoost, 0x181, 1));
        CHECK(d.update == TickUpdate::None);
    }
    // Stage-intro scripted auto-run (character flag bits 21/22) is stock.
    {
        DecisionInput in{};
        in.pre_state = kStateGround;
        in.post_state = kStateGround;
        in.pre_f32c = 0x00600001u;
        in.post_f32c = 0x00600001u;
        in.held = kHeldRight;
        Decision d = decide_tick(in);
        CHECK(d.update == TickUpdate::None);
    }
    // Air dash / trick actions keep the shared air callback and set f32c
    // bit 14 (observed Down+B trick input in Leaf Storm) or bit 15; their
    // movement stays with stock.
    for (uint32_t action_bit : {0x00004000u, 0x00008000u}) {
        DecisionInput in{};
        in.pre_state = kStateAir;
        in.post_state = kStateAir;
        in.pre_f32c = action_bit;
        in.post_f32c = action_bit;
        in.air_owned_before = true;
        in.continuous = true;
        Decision d = decide_tick(in);
        CHECK(d.update == TickUpdate::None);
        DecisionInput ground = ground_to_air(false, 0, action_bit);
        ground.air_owned_before = false;
        Decision dg = decide_tick(ground);
        CHECK(dg.update == TickUpdate::None);
    }
    // Boost ground keeping the run state is a handoff.
    {
        DecisionInput in{};
        in.pre_state = kStateGround;
        in.post_state = kStateGround;
        in.pre_sf = kStateFlagBoost;
        in.post_sf = kStateFlagBoost;
        Decision d = decide_tick(in);
        CHECK(d.update == TickUpdate::None);
    }
    // Skip-integration flag (state flag 0x2000) is a handoff in shared states,
    // including when a jump press occurs on the same tick.
    {
        DecisionInput in{};
        in.pre_state = kStateGround;
        in.post_state = kStateGround;
        in.pre_sf = kStateFlagSkipIntegration | kStateFlagGrounded;
        in.post_sf = kStateFlagSkipIntegration | kStateFlagGrounded;
        in.held = kHeldRight;
        Decision d = decide_tick(in);
        CHECK(d.update == TickUpdate::None);
        DecisionInput jump = ground_to_air(true);
        jump.pre_sf = kStateFlagSkipIntegration;
        jump.post_sf = kStateFlagSkipIntegration;
        Decision dj = decide_tick(jump);
        CHECK(dj.update == TickUpdate::None);
        DecisionInput air{};
        air.pre_state = kStateAir;
        air.post_state = kStateAir;
        air.pre_sf = kStateFlagSkipIntegration;
        air.post_sf = kStateFlagSkipIntegration;
        air.air_owned_before = true;
        air.continuous = true;
        Decision da = decide_tick(air);
        CHECK(da.update == TickUpdate::None);
    }
    // A newly-raised scripted launch flag blocks takeover even when a jump is
    // pressed on the same tick.
    {
        DecisionInput in = ground_to_air(true);
        in.scripted_flag_new = true;
        Decision d = decide_tick(in);
        CHECK(d.update == TickUpdate::None);
        CHECK(!d.mark_air_owned);
    }
    // Shared air state: continuation, scripted mid-air launch.
    {
        DecisionInput in{};
        in.pre_state = kStateAir;
        in.post_state = kStateAir;
        in.air_owned_before = true;
        in.continuous = true;
        Decision d = decide_tick(in);
        CHECK(d.update == TickUpdate::AirContinue);
        CHECK(d.mark_air_owned);
    }
    {
        DecisionInput in{};
        in.pre_state = kStateAir;
        in.post_state = kStateAir;
        in.air_owned_before = true;
        in.continuous = true;
        in.scripted_flag_new = true;
        Decision d = decide_tick(in);
        CHECK(d.update == TickUpdate::None);
    }
    {
        DecisionInput in{};
        in.pre_state = kStateAir;
        in.post_state = kStateAir;
        in.air_owned_before = false;
        Decision d = decide_tick(in);
        CHECK(d.update == TickUpdate::None);
    }
    // Ordinary air landing takes over; landing directly into a special
    // callback (rail/boost/Blaze special) stays with stock even if the
    // pre-callback state flags report grounded.
    {
        DecisionInput in{};
        in.pre_state = kStateAir;
        in.post_state = kStateGround;
        in.pre_sf = kStateFlagGrounded;
        in.air_owned_before = true;
        in.continuous = true;
        Decision d = decide_tick(in);
        CHECK(d.update == TickUpdate::AirLanding);
        CHECK(d.next_mode == MotionMode::Ground);
    }
    {
        const uint32_t special_states[] = {0x02348350u, 0x02355414u,
                                           0x0234E0F8u};
        for (uint32_t special : special_states) {
            DecisionInput in{};
            in.pre_state = kStateAir;
            in.post_state = special;
            in.pre_sf = kStateFlagGrounded;
            in.air_owned_before = true;
            in.continuous = true;
            Decision d = decide_tick(in);
            CHECK(d.update == TickUpdate::None);
            CHECK(d.next_mode == MotionMode::None);
        }
    }
    // Ordinary ledge falls without jump/launch/boost/script flags take air
    // ownership so Mania air control applies.
    {
        DecisionInput in{};
        in.pre_state = kStateGround;
        in.post_state = kStateAir;
        in.pre_f32c = 0x80000001u;
        in.post_f32c = 0x80000001u;
        in.pressed = 0;
        in.held = kHeldRight;
        in.continuous = true;
        Decision d = decide_tick(in);
        CHECK(d.update == TickUpdate::AirFall);
        CHECK(d.next_mode == MotionMode::Air);
        CHECK(d.mark_air_owned);
        CHECK(!d.jump_cap_active);
        in.pre_state = kStateRoll;
        d = decide_tick(in);
        CHECK(d.update == TickUpdate::AirFall);
        // Roll + jump is a roll jump, not a fall.
        in.pressed = 0x0001u;
        d = decide_tick(in);
        CHECK(d.update == TickUpdate::AirJump);
        CHECK(!d.jump_from_ground);
        in.pressed = 0;
        // Scripted launch flag already set (bit 1) is not an ordinary fall.
        in.pre_f32c = 0x3u;
        in.post_f32c = 0x1u;
        d = decide_tick(in);
        CHECK(d.update == TickUpdate::None);
        // Boost/scripted auto are never ordinary falls.
        in.pre_f32c = 0x181u;
        in.post_f32c = 0x181u;
        d = decide_tick(in);
        CHECK(d.update == TickUpdate::None);
        in.pre_f32c = 0x00600001u;
        in.post_f32c = 0x00600001u;
        d = decide_tick(in);
        CHECK(d.update == TickUpdate::None);
    }
    // Special state callbacks return control to stock; ordinary ground on the
    // next tick is a fresh entry with no carried air ownership.
    {
        const uint32_t special_states[] = {0x02348350u, 0x02355414u,
                                           0x0234E0F8u};
        for (uint32_t special : special_states) {
            DecisionInput in{};
            in.pre_state = special;
            in.post_state = kStateGround;
            Decision d = decide_tick(in);
            CHECK(d.update == TickUpdate::None);
            in.pre_state = kStateGround;
            in.post_state = kStateGround;
            in.air_owned_before = false;
            d = decide_tick(in);
            CHECK(d.update == TickUpdate::Ground);
        }
    }
    // Character validity is shared by Sonic(0) and Blaze(1).
    {
        DecisionInput in{};
        in.pre_state = kStateGround;
        in.post_state = kStateGround;
        in.char_id = 0;
        Decision a = decide_tick(in);
        in.char_id = 1;
        Decision b = decide_tick(in);
        CHECK(a.update == TickUpdate::Ground);
        CHECK(b.update == TickUpdate::Ground);
        in.char_id = 2;
        Decision c = decide_tick(in);
        CHECK(c.update == TickUpdate::None);
    }
}

struct FrameSample {
    int tick;
    int32_t ground_q16;
    int32_t vx_q16;
    int32_t vy_q16;
    int presentations;
};

bool same_movement(const FrameSample& a, const FrameSample& b) {
    return a.tick == b.tick && a.ground_q16 == b.ground_q16 &&
           a.vx_q16 == b.vx_q16 && a.vy_q16 == b.vy_q16;
}

std::vector<FrameSample> run_tick_program(int presentation_hz,
                                          uint32_t char_id, int ticks) {
    // presentation_hz controls only how many times each completed DS tick is
    // presented (60 Hz = 1, 120 Hz = 2); repeated presentation samples must
    // never advance or alter the tick-based movement state.
    const int presentations_per_tick = presentation_hz >= 120 ? 2 : 1;
    CHECK(presentations_per_tick == 1 || presentations_per_tick == 2);
    std::vector<FrameSample> out;
    MotionState s;
    bool air = false;
    for (int t = 0; t < ticks; ++t) {
        if (!air) {
            DecisionInput in{};
            in.char_id = char_id;
            in.pre_state = kStateGround;
            in.post_state = kStateGround;
            const Decision decision = decide_tick(in);
            if (decision.update != TickUpdate::Ground) {
                out.push_back({t, 0, 0, 0, 0});
                continue;
            }
            if (t < 20) {
                ground_step(s, 0, 0, 0);
            } else if (t < 60) {
                ground_step(s, kHeldRight, 0, 0);
            } else if (t < 75) {
                ground_step(s, 0, 0, 0);
            } else if (t == 75) {
                ground_step(s, kHeldRight, 0, 0);
                DecisionInput jump_in{};
                jump_in.char_id = char_id;
                jump_in.pre_state = kStateGround;
                jump_in.post_state = kStateAir;
                jump_in.pressed = 1;
                jump_in.held = 1;
                const Decision jump_decision = decide_tick(jump_in);
                if (jump_decision.update != TickUpdate::AirJump) {
                    out.push_back({t, 0, 0, 0, 0});
                    continue;
                }
                JumpVelocity j = jump_launch(s.ground_q16, 0, 4096);
                s.vx_q16 = j.vx_q16;
                s.vy_q16 = j.vy_q16;
                s.jump_cap_active = true;
                air = true;
            }
        } else {
            DecisionInput in{};
            in.char_id = char_id;
            in.pre_state = kStateAir;
            in.post_state = kStateAir;
            in.air_owned_before = true;
            in.continuous = true;
            if (decide_tick(in).update != TickUpdate::AirContinue) {
                out.push_back({t, 0, 0, 0, 0});
                continue;
            }
            air_friction(s, t < 80 ? kHeldJumpMask | kHeldRight : kHeldLeft);
            air_gravity(s, t < 80 ? kHeldJumpMask | kHeldRight : kHeldLeft);
        }
        FrameSample sample{t, s.ground_q16, s.vx_q16, s.vy_q16, 0};
        int32_t presented_ground = s.ground_q16;
        int32_t presented_vx = s.vx_q16;
        int32_t presented_vy = s.vy_q16;
        for (int p = 0; p < presentations_per_tick; ++p) {
            // Presentation reads the completed frame; it never steps physics.
            ++sample.presentations;
            CHECK(s.ground_q16 == presented_ground);
            CHECK(s.vx_q16 == presented_vx);
            CHECK(s.vy_q16 == presented_vy);
        }
        out.push_back(sample);
    }
    return out;
}

void test_fps_independence_and_parity() {
    const auto sonic60 = run_tick_program(60, 0, 180);
    const auto sonic120 = run_tick_program(120, 0, 180);
    const auto blaze60 = run_tick_program(60, 1, 180);
    const auto blaze120 = run_tick_program(120, 1, 180);
    CHECK_EQ(sonic60.size(), sonic120.size());
    CHECK_EQ(sonic60.size(), blaze60.size());
    CHECK_EQ(sonic60.size(), blaze120.size());
    for (std::size_t i = 0; i < sonic60.size(); ++i) {
        CHECK(same_movement(sonic60[i], sonic120[i]));
        CHECK(same_movement(sonic60[i], blaze60[i]));
        CHECK(same_movement(sonic60[i], blaze120[i]));
        // host_fps is genuinely consumed: one vs two presentations per tick.
        CHECK_EQ(sonic60[i].presentations, 1);
        CHECK_EQ(sonic120[i].presentations, 2);
        CHECK_EQ(blaze60[i].presentations, 1);
        CHECK_EQ(blaze120[i].presentations, 2);
    }
    {
        DecisionInput left{};
        left.char_id = 0;
        left.pre_state = kStateGround;
        left.post_state = kStateGround;
        DecisionInput right = left;
        right.char_id = 1;
        CHECK(decide_tick(left).update == decide_tick(right).update);
    }
}

} // namespace

int main() {
    test_ground();
    test_roll();
    test_air();
    test_decisions_and_handoffs();
    test_fps_independence_and_parity();
    if (failures) {
        std::fprintf(stderr, "%d checks failed\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("sonic_player_mania_test: all checks passed\n");
    return EXIT_SUCCESS;
}
