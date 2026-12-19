// SPDX-License-Identifier: GPL-3.0-or-later
// Same real callbacks and fake guest used by the ordinary-motion integration suite.
#include "sonic_player_mania_grip.h"
void test_dry_wall_grip() {
    constexpr uint32_t normal = 0x80000001u;
    auto stage = [&](int style, int id, bool roll, uint8_t a, int pre, uint32_t f) {
        begin_test(style);
        set_u8(kWork + 0x324, static_cast<uint8_t>(id));
        set_u8(kWork + 1, 0x60); // approach roof from a wall
        emit_tick(kWork, [&] {});
        set_u8(kWork + 1, a);
        set_s16(kWork + 0x34, static_cast<int16_t>(pre));
        set_u32(kWork + 0x32c, f);
        if (roll) set_u32(kWork + 0x68, kStateRoll);
    };
    for (int id : {0,1}) {
        for (int sign : {-1,1}) {
            stage(kSonicPhysicsManiaStyle, id, false, 0x80, sign * 508, normal);
            emit_tick(kWork, [&] {
                CHECK_EQ(nds_sonic_mania_grip_gate(kWork, 508), 0);
                set_u32(kWork + 0x68, kStateAir);
                set_u32(kWork + 0x58, 0x007e80d0);
            });
            CHECK_EQ(raw_read_s16(kWork+0x2e), -sign * 496);
            CHECK_EQ(raw_read_s16(kWork+0x30), 0); // no gravity on ground release tick
            emit_tick(kWork, [&] {});
            CHECK_EQ(raw_read_s16(kWork+0x30), 56);
            stage(kSonicPhysicsManiaStyle,id,false,0x80,sign*524,normal);
            emit_tick(kWork,[&]{ CHECK_EQ(nds_sonic_mania_grip_gate(kWork,470),0x1e0u); });
        }
        // 511.75 Q8 rounds to 512 in work RAM but is still a Q16 release.
        stage(kSonicPhysicsManiaStyle,id,false,0x7f,523,normal);
        emit_tick(kWork,[&]{ CHECK_EQ(nds_sonic_mania_grip_gate(kWork,523),0); });
        stage(kSonicPhysicsManiaStyle,id,true,0x80,502,normal);
        emit_tick(kWork,[&]{ CHECK_EQ(nds_sonic_mania_grip_gate(kWork,502),0);
            set_u32(kWork+0x68,kStateAir); set_u32(kWork+0x58,0x007e80d0); });
        CHECK_EQ(raw_read_s16(kWork+0x2e),-496);
        CHECK_EQ(raw_read_s16(kWork+0x30),56); // rolls get gravity on this tick
    }
    for (uint32_t f : {normal | kCharFlagInWater, normal | 0x80u, normal | 2u}) {
        stage(kSonicPhysicsManiaStyle,0,false,0x80,508,f);
        emit_tick(kWork,[&] {
            auto before = snapshot_work(kWork); const auto writes = g_write_calls;
            CHECK_EQ(nds_sonic_mania_grip_gate(kWork,508),508);
            CHECK_EQ(nds_sonic_mania_grip_gate(kWorkB,508),508);
            CHECK(snapshot_work(kWork)==before); CHECK_EQ(g_write_calls,writes);
        });
    }
    stage(kSonicPhysicsOriginal,0,false,0x80,508,normal);
    emit_tick(kWork,[&] {CHECK_EQ(nds_sonic_mania_grip_gate(kWork,508),508);});
    CHECK_EQ(g_write_calls,0);
    stage(kSonicPhysicsManiaStyle,0,false,0x80,508,normal);
    ++g_tick;
    emit_tick(kWork,[&] {CHECK_EQ(nds_sonic_mania_grip_gate(kWork,508),508);});

    constexpr uint16_t down=0x80u;
    struct Sample {int speed; uint16_t held; bool reaches; uint32_t selector;};
    for (int id : {0,1}) for (uint32_t state : {kStateIdle,kStateGround}) {
        for (Sample v : {
            Sample{1536,kHeldRight|down,false,450}, Sample{-1536,kHeldLeft|down,false,450},
            Sample{147,down,false,450}, Sample{-147,down,false,450},
            Sample{148,down,true,129}, Sample{-148,down,true,129},
            Sample{0,down,true,0}, Sample{0,kHeldRight|down,false,450},
            Sample{1000,0,true,450}
        }) {
            begin_test(kSonicPhysicsManiaStyle);
            set_u8(kWork+0x324,static_cast<uint8_t>(id));
            set_u32(kWork+0x33c,0x0234bdacu);
            emit_tick(kWork,[&]{});
            set_u32(kWork+0x68,state);
            set_s16(kWork+0x34,static_cast<int16_t>(v.speed));
            set_u16(kWork+0x420,v.held);
            emit_tick(kWork,[&] {
                const auto before=snapshot_work(kWork); const auto writes=g_write_calls;
                CHECK_EQ(nds_sonic_mania_roll_down(kWork,v.held),v.reaches?v.held:(v.held&~down));
                CHECK_EQ(nds_sonic_mania_roll_selector(kWork,450),v.selector);
                CHECK(snapshot_work(kWork)==before); CHECK_EQ(g_write_calls,writes);
            });
        }
    }
    for (int skip=0;skip<8;++skip) {
        begin_test(skip==0 ? kSonicPhysicsOriginal : kSonicPhysicsManiaStyle);
        set_u32(kWork+0x33c,skip==1 ? 0x0234b123u : 0x0234bdacu);
        emit_tick(kWork,[&]{});
        set_u16(kWork+0x420,kHeldRight|down); set_s16(kWork+0x34,1500);
        if (skip==2) set_u32(kWork+0x68,0x0234bce4u);
        if (skip==3) set_u32(kWork+0x32c,normal|kCharFlagInWater);
        if (skip==4) set_u32(kWork+0x32c,normal|kCharFlagScriptedLaunch);
        if (skip==5) ++g_tick;
        if (skip==6) set_u16(kWork+0x422,kHeldJumpMask);
        if (skip==7) set_u32(kWork+0x58,raw_read_u32(kWork+0x58)&~kStateFlagGrounded);
        emit_tick(kWork,[&] {
            CHECK_EQ(nds_sonic_mania_roll_down(kWork,kHeldRight|down),kHeldRight|down);
            CHECK_EQ(nds_sonic_mania_roll_selector(kWork,1500),1500);
            CHECK_EQ(nds_sonic_mania_roll_down(kWorkB,kHeldRight|down),kHeldRight|down);
        });
    }
}
