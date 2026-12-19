// SPDX-License-Identifier: GPL-3.0-or-later
// End-to-end from real before/after callbacks to the release work field.
#include "sonic_player_mania.h"
#include "sonic_player_mania_platform.h"
#include "sonic_player_mania_runtime.h"
#include "sonic_player_mania_spindash.h"
#include "sonic_player_trace_model.h"
#include <cstdio>
#include <cstdint>
#include <initializer_list>
#include <unordered_map>
namespace {
constexpr uint32_t work = 0x020907C0u;
std::unordered_map<uint32_t,uint8_t> mem;
int style = 0, writes = 0, bad = 0, cases = 0;
uint64_t now = 1;
uint32_t get(uint32_t p, int bytes) {
    uint32_t v = 0;
    for(int i=0;i<bytes;i++) {auto it=mem.find(p+i); if(it!=mem.end()) v|=uint32_t(it->second)<<(8*i);}
    return v;
}
void set(uint32_t p, uint32_t v, int bytes) {
    for(int i=0;i<bytes;i++) mem[p+i]=uint8_t(v>>(8*i));
}
void check(int actual,int expected) {
    ++cases;
    if (actual!=expected) {++bad;std::fprintf(stderr,"spin bridge case %d: %d != %d\n",cases,actual,expected);}
}
void frame(uint32_t from, uint32_t to, uint16_t held, uint16_t press, int stock = 0) {
    set(work+0x68,from,4);set(work+0x420,held,2);set(work+0x422,press,2);
    nds_sonic_mania_callback_before(work,from);
    set(work+0x68,to,4);set(work+0x34,stock,2);
    nds_sonic_mania_callback_after(work);
    nds_sonic_mania_integrate_after(work);
    ++now;
}
}
namespace sonic_mania_platform {
uint8_t read_u8(uint32_t a){return uint8_t(get(a,1));}
int16_t read_s16(uint32_t a){return int16_t(get(a,2));}
uint32_t read_u32(uint32_t a){return get(a,4);}
void write_u16(uint32_t a,int16_t v){++writes;set(a,uint16_t(v),2);}
void write_u32(uint32_t a,uint32_t v){++writes;set(a,v,4);}
uint64_t tick(){return now;}
int physics_style(){return style;}
uint16_t jump_mask(){return sonic_mania::kHeldJumpMask;}
}
int main(){
    using namespace sonic_mania;
    for(int id:{0,1})for(int dir:{-1,1})for(bool water:{false,true})
    for(int gate=0;gate<8;++gate) {
        style=0;nds_sonic_mania_callback_before(work,0);mem.clear();writes=0;now=1;
        style=gate!=1;
        set(sonic_trace_model::kPlayerWorkGlobalAddress,work,4);
        set(work+0x324,id,1);
        set(work+0x58,0x007E00C1u,4);
        set(work+0x32c,water?kCharFlagInWater|1u:1u,4);
        set(0x0206E470u+2,4096,2);
        frame(kStateIdle,kSpinCrouchState,0x80,0x80);
        frame(kSpinCrouchState,kSpinChargeState,0x81,1);
        frame(kSpinChargeState,kSpinChargeState,0x80,0);
        frame(kSpinChargeState,kSpinChargeState,0x82,2);
        switch(gate) {
          case 2: set(work+0x325,1,1); break; // non-player slot
          case 3: set(work+0x32c,get(work+0x32c,4)|kCharFlagBoostMask,4); break;
          case 4: set(work+0x32c,get(work+0x32c,4)|kCharFlagAirAction,4); break;
          case 5: set(work+0x32c,get(work+0x32c,4)|kCharFlagScriptedLaunch,4); break;
          case 6: ++now; break;
          case 7: set(work+0x58,get(work+0x58,4)|kStateFlagSkipIntegration,4);break;
        }
        constexpr int stock = 3333;
        frame(kSpinChargeState,kSpinRollState,0,0,stock*dir);
        check(int16_t(get(work+0x34,2)), (gate ? stock : 2176) * dir);
        if(gate==1)check(writes,0);
    }
    for (int id : {0,1}) for (bool wet : {false,true}) {
        const auto change = [](int next) {
            sonic_mania_reset_for_style_change();
            style = next;
        };
        const auto crouch = [&] {
            change(0); mem.clear(); now = 1;
            set(sonic_trace_model::kPlayerWorkGlobalAddress, work, 4);
            set(work + 0x324, id, 1);
            set(work + 0x58, 0x007E00C1u, 4);
            set(work + 0x32c, wet ? kCharFlagInWater | 1u : 1u, 4);
            set(0x0206E470u + 2, 4096, 2);
            frame(kStateIdle, kSpinCrouchState, 0x80, 0x80);
        };
        constexpr int stock = 3333;
        crouch();
        change(1);
        frame(kSpinCrouchState, kSpinChargeState, 0x81, 1);
        frame(kSpinChargeState, kSpinRollState, 0, 0, stock);
        check(int16_t(get(work + 0x34, 2)), 8 * 256);
        change(0);
        check(int16_t(get(work + 0x34, 2)), 8 * 256); // keeps earned speed
        writes = 0;
        frame(kSpinRollState, kSpinRollState, 0x80, 0x81, stock - 17);
        check(writes, 0);
        check(int16_t(get(work + 0x34, 2)), stock - 17);

        crouch();
        frame(kSpinCrouchState, kSpinChargeState, 0x81, 1);
        change(1); // do not adopt a charge begun with Original
        frame(kSpinChargeState, kSpinChargeState, 0x81, 1);
        frame(kSpinChargeState, kSpinRollState, 0, 0, stock);
        check(int16_t(get(work + 0x34, 2)), stock);

        crouch();
        change(1);
        frame(kSpinCrouchState, kSpinChargeState, 0x81, 1);
        frame(kSpinChargeState, kSpinChargeState, 0x81, 1);
        change(0); change(1); // two settings changes within the same UI visit
        frame(kSpinChargeState, kSpinRollState, 0, 0, stock);
        check(int16_t(get(work + 0x34, 2)), stock);
    }
    std::printf("%d production Spin Dash bridge checks; %d failures\n",cases,bad);
    return bad?1:0;
}
