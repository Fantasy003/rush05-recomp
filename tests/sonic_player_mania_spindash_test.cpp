// SPDX-License-Identifier: GPL-3.0-or-later
#include "sonic_player_mania_spindash.h"
#include <cstdio>
#include <initializer_list>

int main() {
    using namespace sonic_mania;
    int errors = 0, n = 0;
    auto eq = [&](int a, int b) {
        ++n;
        if (a != b) { ++errors; std::fprintf(stderr, "case %d: expected %d, got %d\n", n, b, a); }
    };
    const uint32_t w = 1, C = kSpinCrouchState, S = kSpinChargeState, R = kSpinRollState;
    for (unsigned id = 0; id < 2; ++id) for (auto side : {-1,1}) {
        SpinCharge q; uint64_t tick = 1;
        auto step = [&](uint32_t pre, uint32_t post, int held, int edge, bool ok = true) {
            return q.step(ok, w, id, tick++, pre, post, held, edge, side*3000);
        };
        // Entry only (minimum); held jump does not count again.
        eq(step(C,S,0x81,1),0); eq(step(S,S,0x81,0),0); eq(step(S,R,0,0),side*0x80000);
        // One actual rev, then one decay tick on release.
        eq(step(C,S,0x82,2),0); eq(step(S,S,0x82,2),0); eq(step(S,R,0,0),side*0x88000);
        // Same-tick fresh jump + Down release must count before release.
        eq(step(C,S,0x81,1),0); eq(step(S,R,1,1),side*0x90000);
        eq(step(C,S,0x81,1),0);
        for (int i=0;i<9;++i) {eq(step(S,S,0x81,1),0);eq(step(S,S,0x80,0),0);}
        eq(step(S,R,1,1),side*0xc8000);
        // Natural decay, no negative charge or auto-release.
        eq(step(C,S,0x81,1),0); eq(step(S,S,0x81,1),0);
        for(int i=0;i<900;++i) eq(step(S,S,0x80,0),0);
        eq(step(S,R,0,0),side*0x80000);
        // No hijack after a switch, non-ordinary state, work swap, skipped or duplicated tick.
        eq(step(C,S,0x81,1),0); eq(step(S,S,0x80,0,false),0); eq(step(S,R,0,0),0);
        eq(step(C,S,0x81,1),0); ++tick; eq(step(S,R,0,0),0);
        eq(step(C,S,0x81,1),0); eq(step(S,C,0,0),0); eq(step(S,R,0,0),0);
        eq(step(C,S,0x81,1),0); eq(q.step(true,w+1,id,tick++,S,R,0,0,3000),0);
        eq(step(C,S,0x81,1),0); eq(q.step(true,w,1-id,tick++,S,R,0,0,3000),0);
        eq(step(C,S,0x81,1),0); eq(step(S,S,0x81,1),0); --tick;
        eq(step(S,S,0x81,1),0); eq(step(S,R,0,0),side*0x88000);
    }
    std::printf("%d Spin Dash checks; %d failures\n", n, errors);
    return errors ? 1 : 0;
}
