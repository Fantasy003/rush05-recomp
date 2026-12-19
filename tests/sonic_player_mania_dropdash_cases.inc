// SPDX-License-Identifier: GPL-3.0-or-later
// Uses the real bridge and the existing game-free, isolated fake guest.
void test_mania_dropdash() {
    CHECK_EQ(drop_jump_mask(false), 1); CHECK_EQ(drop_jump_mask(true), 3);
    DropDash st; st.jumped();
    for(int i=0;i<50;++i) st.after_air_step(i==0,true,-0x40001,0x40000);
    CHECK(!st.ready()); st.after_air_step(true,true,-0x40000,0x40000);
    for (int i=0;i<10;++i) st.after_air_step(false,true,0,0x40000);
    for (int i=0;i<30;++i) st.after_air_step(false,false,0,0x40000);
    for (int i=0;i<9;++i) st.after_air_step(false,true,0,0x40000);
    CHECK(!st.ready()); st.after_air_step(false,true,0,0x40000); CHECK(st.ready());
    CHECK(st.cancel_on_release(false)); CHECK(!st.ready());
    st.after_air_step(true,true,0,0x40000); CHECK_EQ(st.phase,DropDash::Off);
    CHECK(drop_faces_left(0x30,false)); CHECK(drop_faces_left(0,true));
    CHECK(!drop_faces_left(0x10,true));
    CHECK_EQ(drop_release_velocity(0,0,0,false), 0x80000);
    CHECK_EQ(drop_release_velocity(-0x10003,-0x10003,0,true), -0x84001);
    CHECK_EQ(drop_release_velocity(0x140000,0x140000,0,false),0xC0000);
    CHECK_EQ(drop_release_velocity(-0x140000,-0x140000,0,true),-0xC0000);
    CHECK_EQ(drop_release_velocity(-0x20001,-0x20001,0,false),0x80000);
    CHECK_EQ(drop_release_velocity(-0x20001,-0x20001,1,false),0x6ffff);
    CHECK_EQ(drop_release_velocity(0x20001,0x20001,1,true),-0x70000);

    for (unsigned ch : {0u,1u}) for (bool wet : {false,true}) {
        auto launch = [&](unsigned direction, bool call_roll, bool expect) {
            constexpr uint32_t stock = kOrdinaryLandingInit;
            set_u16(kWork+0x420, static_cast<uint16_t>(direction));
            set_u16(kWork+0x422, 0);
            set_u32(kWork+0x58, 0x007e80d1);
            CallSite site{kWork};site.before();
            CHECK_EQ(nds_sonic_mania_drop_landing(kWorkB,stock),stock);
            CHECK_EQ(nds_sonic_mania_drop_landing(kWork,0x02351234u),0x02351234u);
            auto fn = nds_sonic_mania_drop_landing(kWork,stock);
            CHECK_EQ(fn,expect ? kOrdinaryRollInit : stock);
            set_u32(kWork+0x68,call_roll && fn==kOrdinaryRollInit ? kStateRoll : kStateGround);
            site.after();guest_integrate(kWork);site.integrate_after();++g_tick;
        };
        auto begin_jump = [&] {
            begin_test(kSonicPhysicsManiaStyle);
            set_u8(kWork+0x324,static_cast<uint8_t>(ch));
            set_u32(kWork+0x32c, wet ? 0x84000001u : 0x80000001u);
            // The first jump after entering Mania is a valid fresh edge.
            set_u16(kWork+0x420,1);set_u16(kWork+0x422,1);
            emit_tick(kWork, []{set_u32(kWork+0x68,kStateAir);set_u32(kWork+0x58,0x007e80d0);});
        };
        auto air = [&](uint16_t held, uint16_t pressed) {
            set_u16(kWork+0x420,held);set_u16(kWork+0x422,pressed);
            emit_tick(kWork,[]{});
        };
        auto charge = [&] {
            begin_jump();air(0,0);air(1,1);
            for(int i=1;i<20;++i){air(1,0);CHECK(!nds_sonic_mania_drop_charged(kWork));}
            air(1,0);CHECK(nds_sonic_mania_drop_charged(kWork));
            CHECK(!nds_sonic_mania_drop_charged(kWorkB));
        };

        begin_jump();for(int i=0;i<50;++i)air(1,0);
        CHECK(!nds_sonic_mania_drop_charged(kWork));launch(0,false,false);
        charge();launch(0x20,true,true); // floor contact wins on the release tick
        CHECK_EQ(raw_read_s16(kWork+0x34), -8*256);
        CHECK(raw_read_u16(kWork+0x5c)&1);CHECK(!nds_sonic_mania_drop_charged(kWork));
        charge();const auto vy=raw_read_s16(kWork+0x30);air(0,0);
        CHECK_EQ(raw_read_s16(kWork+0x30),vy);CHECK(!nds_sonic_mania_drop_charged(kWork));
        launch(0,false,false);
        charge();set_u32(kWork+0x32c,raw_read_u32(kWork+0x32c)|kCharFlagScriptedLaunch);
        CHECK(!nds_sonic_mania_drop_charged(kWork));launch(0,false,false);
        charge();
        const uint32_t animator = kWork + 0x134u;
        CHECK(nds_sonic_drop_visual_angle(kWork, animator, 48) != 48u);
        CHECK(nds_sonic_drop_visual_scale_x(kWork, animator, 4096) != 4096u);
        CHECK(nds_sonic_drop_visual_scale_y(kWork, animator, 4096) != 4096u);
        clear_fake_writes();
        change_style(kSonicPhysicsOriginal);
        CHECK_EQ(g_write_calls, 0);
        CHECK_EQ(nds_sonic_drop_visual_angle(kWork, animator, 48), 48u);
        CHECK_EQ(nds_sonic_drop_visual_scale_x(kWork, animator, 4096), 4096u);
        CHECK_EQ(nds_sonic_drop_visual_scale_y(kWork, animator, 4096), 4096u);
        change_style(kSonicPhysicsManiaStyle); // no guest callback yet
        CHECK(!nds_sonic_mania_drop_charged(kWork));
        CHECK_EQ(nds_sonic_drop_visual_angle(kWork, animator, 48), 48u);
        launch(0, false, false);
        CHECK_EQ(g_write_calls, 0);

        charge();
        clear_fake_writes();
        sonic_mania_discard_for_state_load(); // another timeline, same player block
        CHECK(!nds_sonic_mania_drop_charged(kWork));
        launch(0, false, false);
        CHECK_EQ(g_write_calls, 0);
    }
}
