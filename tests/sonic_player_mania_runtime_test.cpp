// SPDX-License-Identifier: GPL-3.0-or-later
// Game-free integration tests for the real Mania-style runtime callbacks.
//
// The production bridge (src/sonic_player_mania_runtime.cpp) is compiled with
// SONIC_MANIA_TEST_BRIDGE and linked against the fake guest RAM, tick source
// and physics-style provider below. Tests cover:
//   - Original mode performs zero writes.
//   - Mania-style ground acceleration / 40 Right + 55 neutral coast to rest,
//     no stock idle snap near zero, and no work+0x4C collision-offset writes.
//   - Raw Rush jump rise (106.5625 / 45.3125 px) through the real callbacks.
//   - Skipped callback / skip-integration (0x2000) handoffs and resume.
//   - New scripted flag + simultaneous jump, air landing into special callback,
//     ordinary ledge-fall air control, special-exit and collision resume.
//   - Intro flag latch, work-pointer change cleanup, mode-switch cleanup.
//   - One vs two presentation calls per tick and repeated same-tick callbacks
//     do not alter movement (no trace/input schedule is involved).

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <unordered_map>
#include <vector>

#include "sonic_pc_settings.h"
#include "sonic_player_mania.h"
#include "sonic_player_mania_platform.h"
#include "sonic_player_mania_runtime.h"
#include "sonic_player_trace_model.h"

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

constexpr uint32_t kRamBegin = 0x02000000u;
constexpr uint32_t kRamSize = 0x00400000u;
constexpr uint32_t kPlayerGlobal = sonic_trace_model::kPlayerWorkGlobalAddress;
constexpr uint32_t kWork = 0x022D0000u;
constexpr uint32_t kWorkB = 0x022D1000u;
constexpr uint32_t kTrigTable = 0x0206E470u;

std::vector<uint8_t> g_ram;
uint64_t g_tick = 100;
int g_style = kSonicPhysicsOriginal;
uint64_t g_write_calls = 0;
std::unordered_map<uint32_t, uint64_t> g_written_addresses;

inline uint32_t ram_index(uint32_t address) {
    if (address < kRamBegin || address >= kRamBegin + kRamSize) {
        std::fprintf(stderr, "fake bus out of range: 0x%08X\n", address);
        ++failures;
        return 0;
    }
    return address - kRamBegin;
}

uint8_t raw_read_u8(uint32_t address) {
    return g_ram[ram_index(address)];
}
uint16_t raw_read_u16(uint32_t address) {
    const uint32_t i = ram_index(address);
    if (i + 2 > g_ram.size()) {
        ++failures;
        return 0;
    }
    return static_cast<uint16_t>(g_ram[i]) |
           (static_cast<uint16_t>(g_ram[i + 1]) << 8);
}
int16_t raw_read_s16(uint32_t address) {
    return static_cast<int16_t>(raw_read_u16(address));
}
uint32_t raw_read_u32(uint32_t address) {
    const uint32_t i = ram_index(address);
    if (i + 4 > g_ram.size()) {
        ++failures;
        return 0;
    }
    return static_cast<uint32_t>(g_ram[i]) |
           (static_cast<uint32_t>(g_ram[i + 1]) << 8) |
           (static_cast<uint32_t>(g_ram[i + 2]) << 16) |
           (static_cast<uint32_t>(g_ram[i + 3]) << 24);
}
int32_t raw_read_s32(uint32_t address) {
    return static_cast<int32_t>(raw_read_u32(address));
}
void raw_write_u8(uint32_t address, uint8_t value) {
    g_ram[ram_index(address)] = value;
}
void raw_write_u16(uint32_t address, uint16_t value) {
    const uint32_t i = ram_index(address);
    if (i + 2 > g_ram.size()) {
        ++failures;
        return;
    }
    g_ram[i] = static_cast<uint8_t>(value & 0xFFu);
    g_ram[i + 1] = static_cast<uint8_t>((value >> 8) & 0xFFu);
}
void raw_write_u32(uint32_t address, uint32_t value) {
    const uint32_t i = ram_index(address);
    if (i + 4 > g_ram.size()) {
        ++failures;
        return;
    }
    g_ram[i] = static_cast<uint8_t>(value & 0xFFu);
    g_ram[i + 1] = static_cast<uint8_t>((value >> 8) & 0xFFu);
    g_ram[i + 2] = static_cast<uint8_t>((value >> 16) & 0xFFu);
    g_ram[i + 3] = static_cast<uint8_t>((value >> 24) & 0xFFu);
}
void set_s16(uint32_t address, int16_t value) {
    raw_write_u16(address, static_cast<uint16_t>(value));
}
void set_u32(uint32_t address, uint32_t value) { raw_write_u32(address, value); }
void set_s32(uint32_t address, int32_t value) {
    raw_write_u32(address, static_cast<uint32_t>(value));
}
void set_u16(uint32_t address, uint16_t value) { raw_write_u16(address, value); }
void set_u8(uint32_t address, uint8_t value) { raw_write_u8(address, value); }

void setup_trig_table() {
    for (uint32_t angle = 0; angle < 256; ++angle) {
        const double radians =
            2.0 * 3.14159265358979323846 * static_cast<double>(angle) / 256.0;
        const int sine = static_cast<int>(std::lround(std::sin(radians) * 4096.0));
        const int cosine = static_cast<int>(std::lround(std::cos(radians) * 4096.0));
        const uint32_t address = kTrigTable + angle * 64u;
        set_s16(address, static_cast<int16_t>(sine));
        set_s16(address + 2u, static_cast<int16_t>(cosine));
    }
}

void clear_fake_writes() {
    g_write_calls = 0;
    g_written_addresses.clear();
}

bool address_written(uint32_t address) {
    return g_written_addresses.find(address) != g_written_addresses.end();
}

void fill_player(uint32_t work, uint32_t state = kStateGround,
                 int16_t ground = 0, uint32_t f32c = 0x80000001u,
                 uint32_t sf = 0x007E00C1u, uint8_t char_id = 0) {
    for (uint32_t offset = 0; offset < 0x500u; offset += 4u)
        raw_write_u32(work + offset, 0);
    set_u8(work + 0x01u, 0);
    set_s32(work + 0x10u, 0);
    set_s32(work + 0x14u, 0);
    set_s16(work + 0x2eu, 0);
    set_s16(work + 0x30u, 0);
    set_s16(work + 0x34u, ground);
    set_s16(work + 0x40u, 42);
    set_s16(work + 0x42u, 3840);
    set_s16(work + 0x4cu, 7777);
    set_u32(work + 0x58u, sf);
    set_u32(work + 0x68u, state);
    set_u8(work + 0x324u, char_id);
    set_u8(work + 0x325u, 0);
    set_u32(work + 0x32cu, f32c);
    set_u32(work + 0x330u, 0x80000001u);
    set_u32(work + 0x340u, 0);
    set_u32(work + 0x344u, char_id ? 0x02348A54u : 0x02348CA8u);
    set_u16(work + 0x420u, 0);
    set_u16(work + 0x422u, 0);
}

void begin_test(int style, uint32_t work = kWork, int16_t ground = 0) {
    // Force the bridge through its disabled cleanup path before touching RAM.
    g_style = kSonicPhysicsOriginal;
    nds_sonic_mania_callback_before(work, 0);
    nds_sonic_mania_integrate_after(work);
    if (g_ram.size() != kRamSize) g_ram.assign(kRamSize, 0);
    else std::fill(g_ram.begin(), g_ram.end(), 0);
    setup_trig_table();
    set_u32(kPlayerGlobal, work);
    fill_player(work, kStateGround, ground);
    g_tick = 100;
    clear_fake_writes();
    g_style = style;
}

struct CallSite {
    uint32_t work = kWork;
    void before() {
        nds_sonic_mania_callback_before(work, raw_read_u32(work + 0x68u));
    }
    void after() { nds_sonic_mania_callback_after(work); }
    void integrate_after() { nds_sonic_mania_integrate_after(work); }
};

// Minimal flat-stage guest integration used to observe real position deltas.
void guest_integrate(uint32_t work) {
    const uint32_t sf = raw_read_u32(work + 0x58u);
    if ((sf & kStateFlagSkipIntegration) != 0u) return; // 0x0206C530 skip
    const uint32_t state = raw_read_u32(work + 0x68u);
    const int16_t ground = raw_read_s16(work + 0x34u);
    int32_t x = raw_read_s32(work + 0x10u);
    int32_t y = raw_read_s32(work + 0x14u);
    if (state == kStateAir) {
        const int16_t vx = raw_read_s16(work + 0x2eu);
        int16_t vy = raw_read_s16(work + 0x30u);
        if ((sf & kStateFlagGrounded) == 0u)
            vy = static_cast<int16_t>(vy + raw_read_s16(work + 0x40u));
        x += vx;
        y += vy;
        set_s16(work + 0x30u, vy);
    } else if (state == kStateIdle || state == kStateGround ||
               state == kStateRoll) {
        x += ground;
    }
    set_s32(work + 0x10u, x);
    set_s32(work + 0x14u, y);
}

void emit_tick(uint32_t work, const std::function<void()>& guest,
               bool call_before = true,
               const std::function<void()>& same_tick = nullptr) {
    CallSite site{work};
    if (call_before) site.before();
    if (guest) guest();
    site.after();
    guest_integrate(work);
    site.integrate_after();
    if (same_tick) same_tick(); // repeated presentation calls on this tick
    ++g_tick;
}

std::vector<uint8_t> snapshot_work(uint32_t work) {
    std::vector<uint8_t> bytes(0x500u);
    for (uint32_t i = 0; i < bytes.size(); ++i)
        bytes[i] = raw_read_u8(work + i);
    return bytes;
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

void test_original_no_writes_exact() {
    begin_test(kSonicPhysicsOriginal);
    // Direct callback sequence with unchanged guest RAM: memory byte-identical.
    const std::vector<uint8_t> before_work = snapshot_work(kWork);
    CallSite site;
    site.before();
    site.after();
    site.integrate_after();
    CHECK_EQ(g_write_calls, 0);
    CHECK(snapshot_work(kWork) == before_work);
    CHECK_EQ(raw_read_s16(kWork + 0x4cu), 7777);
    // Full tick with jump/air/roll guest transitions in Original mode.
    for (int t = 0; t < 12; ++t) {
        set_u16(kWork + 0x420u, t < 4 ? kHeldRight : 0);
        set_u16(kWork + 0x422u, t == 2 ? 1 : 0);
        emit_tick(kWork, [&]() {
            if (t == 2) {
                set_u32(kWork + 0x68u, kStateAir);
                set_u32(kWork + 0x58u, 0x007E80D0u);
            } else if (t == 7) {
                set_u32(kWork + 0x68u, kStateGround);
                set_u32(kWork + 0x58u, 0x007E00C1u);
            }
        });
        CHECK_EQ(g_write_calls, 0);
    }
    CHECK_EQ(g_write_calls, 0);
    CHECK_EQ(raw_read_s16(kWork + 0x4cu), 7777);
}

void test_ground_coast_and_no_idle_snap() {
    begin_test(kSonicPhysicsManiaStyle);
    // 40 ticks Right: published ground speed +12 Q8 per tick, and stock
    // callback junk in post ground must be overwritten (no double step).
    for (int t = 0; t < 40; ++t) {
        set_u16(kWork + 0x420u, kHeldRight);
        set_u16(kWork + 0x422u, t == 0 ? kHeldRight : 0);
        emit_tick(kWork, [&]() {
            set_s16(kWork + 0x34u,
                    static_cast<int16_t>(raw_read_s16(kWork + 0x34u) + 77));
        });
        CHECK_EQ(raw_read_s16(kWork + 0x34u), (t + 1) * 12);
    }
    CHECK_EQ(raw_read_s32(kWork + 0x10u), 9840); // 38.4375 px in Q8
    // 55 neutral ticks: full coast to rest at neutral tick 40, still rest at 55.
    for (int t = 0; t < 55; ++t) {
        set_u16(kWork + 0x420u, 0);
        set_u16(kWork + 0x422u, 0);
        emit_tick(kWork, [&]() {
            const bool at_rest = raw_read_s16(kWork + 0x34u) == 0;
            // Stock state toggles between Ground and Idle around zero; the
            // bridge must keep publishing exact Mania coast values.
            set_u32(kWork + 0x68u, at_rest ? kStateIdle : kStateGround);
            set_s16(kWork + 0x34u,
                    static_cast<int16_t>(raw_read_s16(kWork + 0x34u) + 55));
        });
        const int expected = t < 40 ? 480 - 12 * (t + 1) : 0;
        CHECK_EQ(raw_read_s16(kWork + 0x34u), expected);
    }
    CHECK_EQ(raw_read_s16(kWork + 0x34u), 0);
    CHECK_EQ(raw_read_s32(kWork + 0x10u), 19200); // exactly 75 px in Q8
    CHECK_EQ(raw_read_s16(kWork + 0x4cu), 7777);
    CHECK(!address_written(kWork + 0x4cu));
}

void test_roll_internal_ownership() {
    begin_test(kSonicPhysicsManiaStyle, kWork, 480);
    // Tick 0 ordinary ground from 480 Q8 (held Down+Right triggers roll entry
    // in the fake guest callback). Ground step adds 12 before roll action.
    set_u16(kWork + 0x420u, kHeldRight | 0x0080u);
    set_u16(kWork + 0x422u, kHeldRight | 0x0080u);
    emit_tick(kWork, [&]() {
        set_u32(kWork + 0x68u, kStateRoll);
    });
    CHECK_EQ(raw_read_s16(kWork + 0x34u), 492);
    // Stock roll callback immediately returns to Ground/Idle; internal roll
    // ownership must still run roll friction (6 Q8/tick) until zero.
    int16_t expected = 492;
    int guard = 0;
    while (expected > 0 && guard < 200) {
        set_u16(kWork + 0x420u, 0);
        set_u16(kWork + 0x422u, 0);
        emit_tick(kWork, [&]() {
            set_u32(kWork + 0x68u, kStateGround);
        });
        expected = static_cast<int16_t>(expected - 6);
        if (expected < 0) expected = 0;
        CHECK_EQ(raw_read_s16(kWork + 0x34u), expected);
        ++guard;
    }
    CHECK_EQ(expected, 0);
    CHECK_EQ(guard, 82);
    CHECK_EQ(raw_read_s16(kWork + 0x4cu), 7777);
    CHECK(!address_written(kWork + 0x4cu));
}

void test_raw_jump_rises() {
    auto run_jump = [](bool tap) -> int32_t {
        begin_test(kSonicPhysicsManiaStyle);
        const int32_t start_y = raw_read_s32(kWork + 0x14u);
        int32_t min_y = start_y;
        for (int t = 0; t < 70; ++t) {
            const bool held_jump = tap ? (t == 0) : true;
            set_u16(kWork + 0x420u, held_jump ? 0x0001u : 0);
            set_u16(kWork + 0x422u, t == 0 ? 0x0001u : 0);
            emit_tick(kWork, [&]() {
                if (t == 0) {
                    set_u32(kWork + 0x68u, kStateAir);
                    set_u32(kWork + 0x58u, 0x007E80D0u);
                } else {
                    set_u32(kWork + 0x68u, kStateAir);
                    set_u32(kWork + 0x58u, 0x007E80D0u);
                }
            });
            if (raw_read_s32(kWork + 0x14u) < min_y)
                min_y = raw_read_s32(kWork + 0x14u);
        }
        CHECK_EQ(raw_read_s16(kWork + 0x4cu), 7777);
        CHECK(!address_written(kWork + 0x4cu));
        return start_y - min_y;
    };
    // Raw Rush collision rise in Q8: 106.5625 px = 27280 Q8;
    // tap 45.3125 px = 11600 Q8.
    CHECK_EQ(run_jump(false), 27280);
    CHECK_EQ(run_jump(true), 11600);
}

void test_skipped_callback_and_skip_integration() {
    begin_test(kSonicPhysicsManiaStyle, kWork, 500);
    set_u16(kWork + 0x420u, kHeldRight);
    set_u16(kWork + 0x422u, 0);
    emit_tick(kWork, [&]() { set_u32(kWork + 0x68u, kStateGround); });
    CHECK_EQ(raw_read_s16(kWork + 0x34u), 512);

    // callback_after without callback_before (the 0x0206C508/514/520 skip
    // paths): read-only no-op.
    clear_fake_writes();
    const std::vector<uint8_t> before = snapshot_work(kWork);
    nds_sonic_mania_callback_after(kWork);
    CHECK_EQ(g_write_calls, 0);
    CHECK(snapshot_work(kWork) == before);

    // Pending snapshot whose tick does not match (interrupted callback) is
    // dropped without writes.
    clear_fake_writes();
    nds_sonic_mania_callback_before(kWork, kStateGround);
    ++g_tick;
    nds_sonic_mania_callback_after(kWork);
    CHECK_EQ(g_write_calls, 0);
    CHECK(snapshot_work(kWork) == before);

    // Skip-integration flag 0x2000 on a shared ordinary ground state: handoff
    // with no writes, then resume promptly from current speed next tick.
    begin_test(kSonicPhysicsManiaStyle, kWork, 500);
    set_u16(kWork + 0x420u, kHeldRight);
    set_u16(kWork + 0x422u, 0);
    emit_tick(kWork, [&]() { set_u32(kWork + 0x68u, kStateGround); });
    CHECK_EQ(raw_read_s16(kWork + 0x34u), 512);
    set_u32(kWork + 0x58u, 0x007E00C1u | kStateFlagSkipIntegration);
    clear_fake_writes();
    const std::vector<uint8_t> before_skip = snapshot_work(kWork);
    emit_tick(kWork, [&]() { set_u32(kWork + 0x68u, kStateGround); });
    CHECK_EQ(g_write_calls, 0);
    CHECK(snapshot_work(kWork) == before_skip);
    CHECK((raw_read_u32(kWork + 0x58u) & kStateFlagSkipIntegration) != 0u);
    // Next ordinary tick: resume from current speed 512 with one Mania step
    // (+12 -> 524), not latched and not double-stepped by stock + Mania.
    set_u32(kWork + 0x58u, 0x007E00C1u);
    set_u16(kWork + 0x420u, kHeldRight);
    set_u16(kWork + 0x422u, 0);
    emit_tick(kWork, [&]() {
        set_u32(kWork + 0x68u, kStateGround);
        set_s16(kWork + 0x34u, 9999); // stock post junk must be overwritten
    });
    CHECK_EQ(raw_read_s16(kWork + 0x34u), 524);
    CHECK_EQ(raw_read_s16(kWork + 0x4cu), 7777);
    CHECK(!address_written(kWork + 0x4cu));
}

void test_transition_cleanup_and_intro_latch() {
    // Mode switch mid-tick restores patched flags/gravity and clears ownership.
    begin_test(kSonicPhysicsManiaStyle, kWork, 0);
    set_u16(kWork + 0x420u, kHeldRight);
    set_u16(kWork + 0x422u, kHeldRight);
    // Guest callback leaves a distinct post sf that the ground patch changes.
    CallSite site;
    site.before();
    set_u32(kWork + 0x68u, kStateGround);
    set_u32(kWork + 0x58u, 0x007E00D1u);
    site.after();
    const uint32_t patched_sf = raw_read_u32(kWork + 0x58u);
    CHECK(patched_sf != 0x007E00D1u);
    // Switch back to Original before integration and clean up.
    g_style = kSonicPhysicsOriginal;
    site.integrate_after();
    CHECK_EQ(raw_read_u32(kWork + 0x58u), 0x007E00D1u);
    CHECK_EQ(raw_read_s16(kWork + 0x40u), 42);
    clear_fake_writes();
    const std::vector<uint8_t> before_orig = snapshot_work(kWork);
    site.before();
    site.after();
    site.integrate_after();
    CHECK_EQ(g_write_calls, 0);
    CHECK(snapshot_work(kWork) == before_orig);

    // Intro flags arm the scripted_ground latch; tail after flags clear holds
    // stock until rest; work-pointer change clears it and never restores +0x4C.
    begin_test(kSonicPhysicsManiaStyle, kWork, 2304);
    set_u32(kWork + 0x32cu, 0x00600001u);
    set_u32(kWork + 0x58u, 0x007E00C1u);
    set_u16(kWork + 0x420u, 0);
    set_u16(kWork + 0x422u, 0);
    emit_tick(kWork, [&]() { set_u32(kWork + 0x68u, kStateGround); });
    CHECK_EQ(g_write_calls, 0);
    // Flags clear while the authored intro tail still carries high speed.
    set_u32(kWork + 0x32cu, 0x00000001u);
    for (int i = 0; i < 3; ++i) {
        emit_tick(kWork, [&]() { set_u32(kWork + 0x68u, kStateGround); });
        CHECK_EQ(g_write_calls, 0);
    }
    CHECK_EQ(raw_read_s16(kWork + 0x34u), 2304);

    // Work pointer changes to a new player at high speed with no intro flags:
    // latch must not carry over; Mania ground step runs immediately.
    set_s16(kWorkB + 0x4cu, 0);
    fill_player(kWorkB, kStateGround, 2400, 0x80000001u, 0x007E00C1u);
    set_s16(kWork + 0x4cu, 7777);
    set_s16(kWorkB + 0x4cu, 8888);
    set_u32(kPlayerGlobal, kWorkB);
    clear_fake_writes();
    set_u16(kWorkB + 0x420u, 0);
    set_u16(kWorkB + 0x422u, 0);
    emit_tick(kWorkB, [&]() {
        set_u32(kWorkB + 0x68u, kStateGround);
        set_s16(kWorkB + 0x34u, 9999);
    });
    CHECK_EQ(raw_read_s16(kWorkB + 0x34u), 2388); // 2400 - 12, one step
    CHECK(g_write_calls > 0);
    CHECK_EQ(raw_read_s16(kWork + 0x4cu), 7777);
    CHECK_EQ(raw_read_s16(kWorkB + 0x4cu), 8888);
    CHECK(!address_written(kWork + 0x4cu));
    CHECK(!address_written(kWorkB + 0x4cu));

    // Work pointer back to a stale intro-latched player; ensure reset happened
    // and old latch is gone (new work at rest resumes Mania immediately).
    begin_test(kSonicPhysicsManiaStyle, kWork, 2304);
    set_u32(kWork + 0x32cu, 0x00600001u);
    emit_tick(kWork, [&]() { set_u32(kWork + 0x68u, kStateGround); });
    CHECK_EQ(g_write_calls, 0);
    fill_player(kWorkB, kStateGround, 0);
    set_u32(kPlayerGlobal, kWorkB);
    set_u16(kWorkB + 0x420u, kHeldRight);
    set_u16(kWorkB + 0x422u, 0);
    clear_fake_writes();
    emit_tick(kWorkB, [&]() { set_u32(kWorkB + 0x68u, kStateGround); });
    CHECK_EQ(raw_read_s16(kWorkB + 0x34u), 12); // accelerated from rest
    CHECK(g_write_calls > 0);
}

void test_special_exit_collision_and_ledge_fall() {
    // Special exit into ordinary ground at high speed resumes Mania physics
    // promptly from current speed (no latch until stop, no double step).
    begin_test(kSonicPhysicsManiaStyle, kWork, 3000);
    set_u32(kWork + 0x68u, 0x02355414u);
    set_u32(kWork + 0x58u, 0x007E00C1u);
    set_u32(kWork + 0x32cu, 0x00000001u);
    set_u16(kWork + 0x420u, 0);
    set_u16(kWork + 0x422u, 0);
    // Tick 0: special callback exits to ordinary ground -> still stock tick.
    clear_fake_writes();
    emit_tick(kWork, [&]() { set_u32(kWork + 0x68u, kStateGround); });
    CHECK_EQ(g_write_calls, 0);
    // Tick 1: first ordinary ground tick -> Mania coast 3000 -> 2988.
    emit_tick(kWork, [&]() {
        set_u32(kWork + 0x68u, kStateGround);
        set_s16(kWork + 0x34u, 1234); // stock post value must be replaced
    });
    CHECK_EQ(raw_read_s16(kWork + 0x34u), 2988);
    // Collision changes carried speed before the callback (3000-ish -> 100):
    // resync from current speed and apply exactly one Mania ground step.
    set_s16(kWork + 0x34u, 100);
    set_u16(kWork + 0x420u, kHeldRight);
    set_u16(kWork + 0x422u, 0);
    emit_tick(kWork, [&]() {
        set_u32(kWork + 0x68u, kStateGround);
        set_s16(kWork + 0x34u, 999); // stock post value must be replaced
    });
    CHECK_EQ(raw_read_s16(kWork + 0x34u), 112);
    CHECK_EQ(raw_read_s16(kWork + 0x4cu), 7777);

    // Ordinary ledge fall gets air ownership and Mania air control.
    begin_test(kSonicPhysicsManiaStyle, kWork, 0);
    for (int t = 0; t < 10; ++t) { // reach 120 Q8 = 0.46875 px/tick
        set_u16(kWork + 0x420u, kHeldRight);
        set_u16(kWork + 0x422u, t == 0 ? kHeldRight : 0);
        emit_tick(kWork, [&]() { set_u32(kWork + 0x68u, kStateGround); });
    }
    CHECK_EQ(raw_read_s16(kWork + 0x34u), 120);
    // Ledge fall tick: Ground -> Air, no jump/launch/boost/script flags.
    set_u32(kWork + 0x32cu, 0x80000001u);
    set_u16(kWork + 0x420u, kHeldRight);
    set_u16(kWork + 0x422u, 0);
    const int32_t x_before_fall = raw_read_s32(kWork + 0x10u);
    const int32_t y_before_fall = raw_read_s32(kWork + 0x14u);
    emit_tick(kWork, [&]() {
        set_u32(kWork + 0x68u, kStateAir);
        set_u32(kWork + 0x58u, 0x007E80D0u);
    });
    // AirFall publishes tangent vx=120 and lets integration add 56 gravity.
    CHECK_EQ(raw_read_s16(kWork + 0x2eu), 120);
    CHECK_EQ(raw_read_s16(kWork + 0x30u), 56);
    CHECK_EQ(raw_read_s32(kWork + 0x10u) - x_before_fall, 120);
    CHECK_EQ(raw_read_s32(kWork + 0x14u) - y_before_fall, 56);
    // Next air tick: AirContinue applies Mania air steer (+24 -> 144) and
    // gravity (+56 -> 112), proving air control is owned.
    emit_tick(kWork, [&]() {
        set_u32(kWork + 0x68u, kStateAir);
        set_u32(kWork + 0x58u, 0x007E80D0u);
        set_u32(kWork + 0x32cu, 0x80000001u);
    });
    CHECK_EQ(raw_read_s16(kWork + 0x2eu), 144);
    CHECK_EQ(raw_read_s16(kWork + 0x30u), 112);
    CHECK_EQ(raw_read_s16(kWork + 0x4cu), 7777);
    CHECK(!address_written(kWork + 0x4cu));

    // Authored launch (f32c bit 1 already active before callback) is not an
    // ordinary ledge fall and stays with stock.
    begin_test(kSonicPhysicsManiaStyle, kWork, 200);
    set_u32(kWork + 0x32cu, 0x00000003u);
    set_u16(kWork + 0x420u, 0);
    set_u16(kWork + 0x422u, 0);
    clear_fake_writes();
    emit_tick(kWork, [&]() {
        set_u32(kWork + 0x68u, kStateAir);
        set_u32(kWork + 0x32cu, 0x00000001u);
        set_u32(kWork + 0x58u, 0x007E80D0u);
        set_s16(kWork + 0x2eu, 1000);
        set_s16(kWork + 0x30u, -500);
    });
    CHECK_EQ(g_write_calls, 0);
    CHECK_EQ(raw_read_s16(kWork + 0x2eu), 1000);
    // Air ownership must still be unowned on the following air tick.
    clear_fake_writes();
    emit_tick(kWork, [&]() {
        set_u32(kWork + 0x68u, kStateAir);
        set_u32(kWork + 0x58u, 0x007E80D0u);
    });
    CHECK_EQ(g_write_calls, 0);

    // New scripted flag with a simultaneous jump press stays with stock.
    begin_test(kSonicPhysicsManiaStyle, kWork, 0);
    set_u16(kWork + 0x420u, 0x0001u);
    set_u16(kWork + 0x422u, 0x0001u);
    clear_fake_writes();
    emit_tick(kWork, [&]() {
        set_u32(kWork + 0x68u, kStateAir);
        set_u32(kWork + 0x32cu, 0x00000003u); // bit 1 raised in callback
        set_u32(kWork + 0x58u, 0x007E80D0u);
        set_s16(kWork + 0x30u, 321);
    });
    CHECK_EQ(g_write_calls, 0);
    // Stock guest integration applied Rush gravity (321 + 42); the bridge did
    // not overwrite the velocity with a Mania jump.
    CHECK_EQ(raw_read_s16(kWork + 0x30u), 363);
    CHECK(raw_read_s16(kWork + 0x30u) != -1720);

    // Trick/air-action flag (f32c bit 14, observed from Down+B input in air)
    // hands an owned air jump back to stock without Mania writes.
    begin_test(kSonicPhysicsManiaStyle, kWork, 0);
    set_u16(kWork + 0x420u, 0x0001u);
    set_u16(kWork + 0x422u, 0x0001u);
    emit_tick(kWork, [&]() {
        set_u32(kWork + 0x68u, kStateAir);
        set_u32(kWork + 0x58u, 0x007E80D0u);
    });
    set_u16(kWork + 0x420u, 0x0001u);
    set_u16(kWork + 0x422u, 0u);
    // Owned AirContinue tick gets the trick input flag in the callback.
    clear_fake_writes();
    emit_tick(kWork, [&]() {
        set_u32(kWork + 0x68u, kStateAir);
        set_u32(kWork + 0x58u, 0x007E80D0u);
        set_u32(kWork + 0x32cu, 0x80004183u);
    });
    CHECK_EQ(g_write_calls, 0);
    // The following air tick must remain unowned with stock movement.
    clear_fake_writes();
    emit_tick(kWork, [&]() {
        set_u32(kWork + 0x68u, kStateAir);
        set_u32(kWork + 0x58u, 0x007E80D0u);
    });
    CHECK_EQ(g_write_calls, 0);

    // Air landing directly into a special callback does not take over even
    // when pre-callback flags report grounded.
    begin_test(kSonicPhysicsManiaStyle, kWork, 0);
    // Jump tick and one AirContinue tick to own air.
    set_u16(kWork + 0x420u, 0x0001u);
    set_u16(kWork + 0x422u, 0x0001u);
    emit_tick(kWork, [&]() {
        set_u32(kWork + 0x68u, kStateAir);
        set_u32(kWork + 0x58u, 0x007E80D0u);
    });
    set_u16(kWork + 0x422u, 0);
    emit_tick(kWork, [&]() {
        set_u32(kWork + 0x68u, kStateAir);
        set_u32(kWork + 0x58u, 0x007E80D0u);
    });
    // Landing callback jumps straight to a special state with grounded flag.
    set_u32(kWork + 0x58u, 0x007E80D1u);
    set_u16(kWork + 0x420u, 0);
    clear_fake_writes();
    emit_tick(kWork, [&]() {
        set_u32(kWork + 0x68u, 0x02348350u);
        set_u32(kWork + 0x58u, 0x007E80D1u);
        set_s16(kWork + 0x34u, 555);
    });
    CHECK_EQ(g_write_calls, 0);
    CHECK_EQ(raw_read_s32(kWork + 0x68u), 0x02348350u);
    CHECK_EQ(raw_read_s16(kWork + 0x34u), 555);
}

struct ProgramSample {
    int32_t x = 0;
    int32_t y = 0;
    int16_t ground = 0;
    int16_t vx = 0;
    int16_t vy = 0;
    bool operator==(const ProgramSample& o) const {
        return x == o.x && y == o.y && ground == o.ground &&
               vx == o.vx && vy == o.vy;
    }
};

struct ProgramResult {
    std::vector<ProgramSample> samples;
    int presentation_calls = 0;
};

ProgramResult run_bridge_program(int presentation_calls_per_tick,
                                 bool repeat_callbacks) {
    begin_test(kSonicPhysicsManiaStyle);
    ProgramResult result;
    int jumped_at = 55;
    for (int t = 0; t < 80; ++t) {
        uint16_t held = 0;
        uint16_t pressed = 0;
        if (t < 25) {
            held = kHeldRight;
            if (t == 0) pressed = kHeldRight;
        } else if (t >= jumped_at && t < jumped_at + 10) {
            held = 0x0001u;
            if (t == jumped_at) pressed = 0x0001u;
        }
        set_u16(kWork + 0x420u, held);
        set_u16(kWork + 0x422u, pressed);
        ProgramSample baseline{};
        const auto sample = [&]() {
            return ProgramSample{raw_read_s32(kWork + 0x10u),
                                 raw_read_s32(kWork + 0x14u),
                                 raw_read_s16(kWork + 0x34u),
                                 raw_read_s16(kWork + 0x2eu),
                                 raw_read_s16(kWork + 0x30u)};
        };
        emit_tick(
            kWork,
            [&]() {
                if (t < jumped_at) {
                    set_u32(kWork + 0x68u, kStateGround);
                } else if (t == jumped_at) {
                    set_u32(kWork + 0x68u, kStateAir);
                    set_u32(kWork + 0x58u, 0x007E80D0u);
                } else {
                    set_u32(kWork + 0x68u, kStateAir);
                    set_u32(kWork + 0x58u, 0x007E80D0u);
                }
            },
            true, [&]() {
                baseline = sample();
                for (int p = 0; p < presentation_calls_per_tick; ++p) {
                    ++result.presentation_calls;
                    // Presentation only reads the completed frame; duplicate
                    // hook callbacks for the same tick must be read-only no-ops.
                    if (repeat_callbacks) {
                        const std::vector<uint8_t> snapshot =
                            snapshot_work(kWork);
                        clear_fake_writes();
                        CallSite site;
                        site.before();
                        site.after();
                        site.integrate_after();
                        CHECK_EQ(g_write_calls, 0);
                        CHECK(snapshot_work(kWork) == snapshot);
                    }
                    CHECK(sample() == baseline);
                }
            });
        result.samples.push_back(baseline);
    }
    return result;
}

void test_presentation_independence() {
    const ProgramResult one = run_bridge_program(1, false);
    const ProgramResult two = run_bridge_program(2, false);
    const ProgramResult two_repeat = run_bridge_program(2, true);
    CHECK_EQ(one.samples.size(), two.samples.size());
    CHECK_EQ(one.samples.size(), two_repeat.samples.size());
    CHECK_EQ(one.presentation_calls, 80);
    CHECK_EQ(two.presentation_calls, 160);
    CHECK_EQ(two_repeat.presentation_calls, 160);
    for (std::size_t i = 0; i < one.samples.size(); ++i) {
        CHECK(one.samples[i] == two.samples[i]);
        CHECK(one.samples[i] == two_repeat.samples[i]);
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Fake platform implementation (the real runtime callbacks call into this).
// ---------------------------------------------------------------------------
namespace sonic_mania_platform {

uint8_t read_u8(uint32_t address) { return raw_read_u8(address); }
int16_t read_s16(uint32_t address) { return raw_read_s16(address); }
uint32_t read_u32(uint32_t address) { return raw_read_u32(address); }
void write_u16(uint32_t address, int16_t value) {
    ++g_write_calls;
    ++g_written_addresses[address];
    raw_write_u16(address, static_cast<uint16_t>(value));
}
void write_u32(uint32_t address, uint32_t value) {
    ++g_write_calls;
    ++g_written_addresses[address];
    raw_write_u32(address, value);
}
uint64_t tick() { return g_tick; }
int physics_style() { return g_style; }

} // namespace sonic_mania_platform

int main() {
    test_original_no_writes_exact();
    test_ground_coast_and_no_idle_snap();
    test_roll_internal_ownership();
    test_raw_jump_rises();
    test_skipped_callback_and_skip_integration();
    test_transition_cleanup_and_intro_latch();
    test_special_exit_collision_and_ledge_fall();
    test_presentation_independence();
    if (failures) {
        std::fprintf(stderr, "sonic_player_mania_runtime_test: %d failure(s)\n",
                     failures);
        return EXIT_FAILURE;
    }
    std::printf("sonic_player_mania_runtime_test: all checks passed\n");
    return EXIT_SUCCESS;
}
