// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdint>
#include <cstdio>
#include "sonic_player_mania_platform.h"
namespace { constexpr uint32_t work=0x020907c0u, body=work+0x134u; bool charged=false, left=false; uint64_t ticks=0; }
extern "C" bool nds_sonic_mania_drop_charged(uint32_t p){return charged && p==work;}
namespace sonic_mania_platform {
uint8_t read_u8(uint32_t addr) {return static_cast<uint8_t>(addr==work+0x5cu && left);}
uint64_t tick(){return ticks;}
}
#include "sonic_player_mania_drop_visual.inc"
int main(){
    unsigned checks=0, errors=0;
    auto check=[&](bool ok){ ++checks; if(!ok) ++errors; };
    for(unsigned who=0;who<4;++who) for(unsigned phase=0;phase<32;++phase)
    for(unsigned enabled=0;enabled<2;++enabled) for(unsigned facing=0;facing<2;++facing){
        const uint32_t w=who==1?work+0x1000:who==2?0:work;
        const uint32_t a=who==3?body+32:w+0x134;
        charged=enabled; left=facing; ticks=phase;
        const auto angle=nds_sonic_drop_visual_angle(w,a,27);
        const auto sx=nds_sonic_drop_visual_scale_x(w,a,4096), sy=nds_sonic_drop_visual_scale_y(w,a,4096);
        if(enabled && who==0) {
            check(angle==((27u+(left?0u-18u-(phase&7)*32u:18u+(phase&7)*32u))&255u));
            check(sx>4096 && sy<4096); check(sx*sy>16600000u && sx*sy<16900000u);
        } else { check(angle==27u);check(sx==4096&&sy==4096); }
        check(nds_sonic_drop_visual_scale_x(w,a,0)==0);
        check(nds_sonic_drop_visual_scale_y(w,a,0xfffffff0u)==0xfffffff0u);
    }
    std::printf("Drop Dash native spin appearance: %u render-register checks, %u failures.\n",checks,errors);
    return errors!=0;
}
