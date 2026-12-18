// SPDX-License-Identifier: GPL-3.0-or-later
// Trace hooks and movement bridge entry points for the shared ARM9 task update
// (0x0206C3D0).
//
// The fixed-ARM9 function at 0x0206C3D0 is reached from more than one task,
// so every hook call is gated on `work == [0x0236AC60]` (the overlay-0 BSS
// word holding the active player task pointer). Tracing reads guest memory;
// when NDS_SONIC_PLAYER_INPUT names a tick-keyed button schedule it publishes
// that schedule through the runner's normal key-input path. Movement writes
// are delegated to sonic_player_mania_runtime and occur only while PC Settings
// selects Mania-style physics; Original physics performs zero movement writes.
//
// Environment variables (all optional; tracing stays off when unset/invalid):
//   NDS_SONIC_PLAYER_TRACE      Output trace path. Unset/empty disables hooks.
//   NDS_SONIC_PLAYER_TRACE_ARM  Arm file. While set, recording/input waits for
//                               this file to exist; its first observed tick is
//                               trace tick 0. Unset arms on first gated hit.
//   NDS_SONIC_PLAYER_INPUT      Input schedule file, one "<tick> <pressed>"
//                               line per change (decimal or 0x). Pressed bits:
//                               0 A, 1 B, 2 Select, 3 Start, 4 Right, 5 Left,
//                               6 Up, 7 Down, 8 R, 9 L. Held from that tick.
//   NDS_SONIC_PLAYER_LABEL      Free-form label copied to the trace header.

#include "sonic_player_trace.h"
#include "sonic_player_trace_model.h"
#include "sonic_player_mania_runtime.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "runtime_arm.h"
#include "io.h"

namespace {

using namespace sonic_trace_model;

constexpr uint32_t kPlayerWorkGlobal = kPlayerWorkGlobalAddress;
constexpr uint32_t kZoneStateBase = 0x022C4560u;
constexpr uint32_t kInputStateBase = 0x022503E0u;
constexpr uint32_t kGameContextBase = 0x022C4490u;
constexpr uint32_t kOverlayBssProbe = 0x0236AC40u;
constexpr uint32_t kWorkDumpLimit = kPlayerWorkSpan;

inline uint16_t r16(uint32_t address) { return bus_read_u16(address); }
inline int16_t rs16(uint32_t address) {
    return static_cast<int16_t>(bus_read_u16(address));
}
inline uint32_t r32(uint32_t address) { return bus_read_u32(address); }
inline int32_t rs32(uint32_t address) {
    return static_cast<int32_t>(bus_read_u32(address));
}

struct Snapshot {
    int32_t x = 0, y = 0, z = 0, tx = 0, ty = 0;
    int16_t dx = 0, dy = 0, dz = 0;     // +0x28/+0x2a/+0x2c displacement
    int16_t vx = 0, vy = 0;             // +0x2e/+0x30 signed velocity
    int16_t ground = 0;                 // +0x34 signed ground speed
    int16_t rx = 0, ry = 0, rz = 0;     // +0x36.. +0x3a injected/scratch
    int16_t slx = 0, sly = 0, gravity = 0, terminal = 0, direction = 0, clamp = 0;
    int16_t hitx = 0, hity = 0, svx = 0, svy = 0, svz = 0;
    uint32_t cf = 0, sf = 0;
    uint16_t status = 0, timer = 0, d8 = 0, hdr0c = 0;
    int16_t angle = 0;                   // work+0x01 signed ground angle byte
    uint32_t st68 = 0, st6c = 0, st70 = 0, f78 = 0, f7c = 0;
    uint32_t o80 = 0, p84 = 0, r88 = 0, a8c = 0;
    uint32_t q124 = 0, q128 = 0, q12c = 0, m130 = 0;
    uint8_t char_id = 0, slot = 0;       // +0x324/+0x325
    uint32_t f32c = 0, f330 = 0;         // +0x32c/+0x330 flags
    uint32_t jump_cb = 0;                // +0x340 jump callback (0234AC58)
    uint8_t jump_cb_valid = 0;
    uint32_t char_fn = 0;                // +0x344 character/controller pointer
    uint16_t held = 0, pressed = 0;      // consumed input +0x420/+0x422
    uint16_t w424 = 0, w426 = 0;         // adjacent discovery words
    uint16_t in_cur = 0, in_prev = 0, in_pressed = 0, in_released = 0, in_held = 0;
    uint16_t z0 = 0, z10 = 0;
    uint32_t z14 = 0, z18 = 0, z20 = 0, z24 = 0;
    uint8_t z1c = 0, z1d = 0;
};

Snapshot capture_snapshot(uint32_t work) {
    Snapshot s{};
    if (!valid_work_pointer(work)) return s;
    s.angle = static_cast<int16_t>(static_cast<int8_t>(bus_read_u8(work + 0x01u)));
    s.hdr0c = r16(work + 0x0cu);
    s.x = rs32(work + 0x10u);
    s.y = rs32(work + 0x14u);
    s.z = rs32(work + 0x18u);
    s.tx = rs32(work + 0x1cu);
    s.ty = rs32(work + 0x20u);
    s.dx = rs16(work + 0x28u);
    s.dy = rs16(work + 0x2au);
    s.dz = rs16(work + 0x2cu);
    s.vx = rs16(work + 0x2eu);
    s.vy = rs16(work + 0x30u);
    s.ground = rs16(work + 0x34u);
    s.rx = rs16(work + 0x36u);
    s.ry = rs16(work + 0x38u);
    s.rz = rs16(work + 0x3au);
    s.slx = rs16(work + 0x3cu);
    s.sly = rs16(work + 0x3eu);
    s.gravity = rs16(work + 0x40u);
    s.terminal = rs16(work + 0x42u);
    s.direction = rs16(work + 0x44u);
    s.clamp = rs16(work + 0x48u);
    s.hitx = rs16(work + 0x4au);
    s.hity = rs16(work + 0x4cu);
    s.svx = rs16(work + 0x4eu);
    s.svy = rs16(work + 0x50u);
    s.svz = rs16(work + 0x52u);
    s.cf = r32(work + 0x54u);
    s.sf = r32(work + 0x58u);
    s.status = r16(work + 0x5cu);
    s.timer = r16(work + 0x62u);
    s.d8 = r16(work + 0xd8u);
    s.st68 = r32(work + 0x68u);
    s.st6c = r32(work + 0x6cu);
    s.st70 = r32(work + 0x70u);
    s.f78 = r32(work + 0x78u);
    s.f7c = r32(work + 0x7cu);
    s.o80 = r32(work + 0x80u);
    s.p84 = r32(work + 0x84u);
    s.r88 = r32(work + 0x88u);
    s.a8c = r32(work + 0x8cu);
    s.q124 = r32(work + 0x124u);
    s.q128 = r32(work + 0x128u);
    s.q12c = r32(work + 0x12cu);
    s.m130 = r32(work + 0x130u);
    // Player-task fields verified for the USA ROM (all inside the validated
    // 0x500-byte work span).
    s.char_id = bus_read_u8(work + 0x324u);
    s.slot = bus_read_u8(work + 0x325u);
    s.f32c = r32(work + 0x32cu);
    s.f330 = r32(work + 0x330u);
    s.jump_cb = r32(work + 0x340u);
    s.jump_cb_valid = valid_state_pointer(s.jump_cb) ? 1u : 0u;
    s.char_fn = r32(work + 0x344u);
    s.held = r16(work + 0x420u);
    s.pressed = r16(work + 0x422u);
    s.w424 = r16(work + 0x424u);
    s.w426 = r16(work + 0x426u);
    s.in_cur = r16(kInputStateBase + 0x00u);
    s.in_prev = r16(kInputStateBase + 0x02u);
    s.in_pressed = r16(kInputStateBase + 0x04u);
    s.in_released = r16(kInputStateBase + 0x06u);
    s.in_held = r16(kInputStateBase + 0x08u);
    s.z0 = r16(kZoneStateBase + 0x00u);
    s.z10 = r16(kZoneStateBase + 0x10u);
    s.z14 = r32(kZoneStateBase + 0x14u);
    s.z18 = r32(kZoneStateBase + 0x18u);
    s.z1c = bus_read_u8(kZoneStateBase + 0x1cu);
    s.z1d = bus_read_u8(kZoneStateBase + 0x1du);
    s.z20 = r32(kZoneStateBase + 0x20u);
    s.z24 = r32(kZoneStateBase + 0x24u);
    return s;
}

struct TraceState {
    bool initialized = false;
    bool enabled = false;
    bool arm_required = false;
    bool armed = false;
    std::FILE* file = nullptr;
    std::string trace_path;
    std::string arm_path;
    std::string input_path;
    std::string label;
    std::string stage;
    std::vector<InputEvent> schedule;
    bool schedule_ok = true;
    uint64_t origin_vblank = 0;
    uint64_t origin_insn = 0;
    bool origin_set = false;
    uint64_t seq = 0;
    uint64_t last_arm_poll_vblank = UINT64_MAX;
    bool pending = false;
    Snapshot pending_snapshot{};
    uint32_t pending_state = 0;
    uint64_t pending_vblank = 0;
    uint32_t last_applied_tick = UINT32_MAX;
    uint16_t current_buttons = 0;
    uint64_t input_writes = 0;
    uint64_t calls_before = 0, calls_after = 0;
    uint64_t reject_unmatched = 0, reject_state = 0;
    uint64_t traced_before = 0, traced_after = 0, callbacks = 0;
};

TraceState g_trace;

const char* env_text(const char* name) {
    const char* value = std::getenv(name);
    return value ? value : "";
}

void write_raw(TraceState& s, const std::string& line) {
    if (!s.file) return;
    std::fwrite(line.data(), 1, line.size(), s.file);
    std::fputc('\n', s.file);
}

void write_hex_dump(TraceState& s, const char* tag, uint32_t address, uint32_t bytes) {
    char header[160];
    std::snprintf(header, sizeof(header), "# dump %s addr=0x%08X bytes=0x%X",
                  tag, address, bytes);
    write_raw(s, header);
    std::string line;
    for (uint32_t offset = 0; offset < bytes; offset += 32u) {
        char prefix[32];
        std::snprintf(prefix, sizeof(prefix), "# %08X ", address + offset);
        line = prefix;
        const uint32_t count = (bytes - offset < 32u) ? (bytes - offset) : 32u;
        for (uint32_t i = 0; i < count; ++i) {
            char b[4];
            std::snprintf(b, sizeof(b), "%02X", bus_read_u8(address + offset + i));
            line += b;
        }
        write_raw(s, line);
    }
}

bool load_schedule(TraceState& s) {
    if (s.input_path.empty()) return true;
    std::ifstream input(s.input_path);
    if (!input) {
        s.schedule_ok = false;
        write_raw(s, "# input_error cannot_open");
        return false;
    }
    std::string line;
    uint64_t line_number = 0;
    while (std::getline(input, line)) {
        ++line_number;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const char* first = line.c_str();
        while (*first == ' ' || *first == '\t') ++first;
        if (*first == '\0' || *first == '#') continue;
        InputEvent event{};
        if (!parse_input_line(line.c_str(), &event)) {
            s.schedule_ok = false;
            char message[160];
            std::snprintf(message, sizeof(message), "# input_error line=%llu",
                          static_cast<unsigned long long>(line_number));
            write_raw(s, message);
            continue;
        }
        s.schedule.push_back(event);
    }
    if (!input_schedule_sorted(s.schedule.data(), s.schedule.size())) {
        s.schedule_ok = false;
        write_raw(s, "# input_error unsorted_ticks");
    }
    return s.schedule_ok;
}

void init_trace(TraceState& s) {
    s.initialized = true;
    const char* path = env_text("NDS_SONIC_PLAYER_TRACE");
    if (!path[0]) return;
    s.trace_path = path;
    s.arm_path = env_text("NDS_SONIC_PLAYER_TRACE_ARM");
    s.input_path = env_text("NDS_SONIC_PLAYER_INPUT");
    s.label = env_text("NDS_SONIC_PLAYER_LABEL");
    s.stage = env_text("NDS_SONIC_PLAYER_STAGE");
    if (s.stage.empty()) s.stage = "unset";
    for (char& c : s.stage) {
        const bool safe = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                          (c >= 'A' && c <= 'Z') || c == '_' || c == '-' || c == '.';
        if (!safe) c = '_';
    }
    s.arm_required = !s.arm_path.empty();
    s.file = std::fopen(s.trace_path.c_str(), "w");
    if (!s.file) return;
    s.enabled = true;
    write_raw(s, "# sonic_player_trace version=1");
    if (!s.label.empty()) write_raw(s, "# label=" + s.label);
    write_raw(s, "# stage=" + s.stage +
                 " (harness-selected stage; character is read from work+0x324: 0=sonic 1=blaze)");
    write_raw(s, "# hook_before=0x0206C528 hook_after=0x0206C52C "
                 "gate_global=0x0236AC60 state_offset=0x68");
    write_raw(s, "# origin=first_gated_tick_after_arm; tick=relative_vblank9; "
                 "cb=before-and-after-same-tick; fields b_=before a_=after");
    write_raw(s, "# snapshot_offsets angle=work+0x01(s8) x/y/z=+0x10/14/18(Q8) "
                 "dx/dy/dz=+0x28/2a/2c vx/vy=+0x2e/30(s16) ground=+0x34(s16) "
                 "raw=+0x36..3a slope=+0x3c/3e gravity=+0x40 terminal=+0x42 "
                 "dir=+0x44 clamp=+0x48 saved=+0x4e/50/52 cf=+0x54 sf=+0x58 "
                 "status=+0x5c timer=+0x62 callbacks=+0x68/6c/70/78/7c bind=+0x80/84/88 "
                 "action=+0x8c states=+0x124/128/12c mover=+0x130 "
                 "char=+0x324 slot=+0x325 flags=+0x32c/330 jump_cb=+0x340 "
                 "char_fn=+0x344 held=+0x420 pressed=+0x422 raw424=+0x424/426");
    write_raw(s, "# sf bits: floor=0x01 gravity=0x80 slope=0x40 skip=0x2000; "
                 "jump callback +0x340 installs +0x68 jump action");
    write_raw(s, "# input_script=active_high_bits A=1 B=2 Select=4 Start=8 "
                 "Right=0x10 Left=0x20 Up=0x40 Down=0x80 R=0x100 L=0x200");
    if (!s.input_path.empty()) {
        load_schedule(s);
        char counts[160];
        std::snprintf(counts, sizeof(counts), "# input_schedule_events=%llu ok=%d",
                      static_cast<unsigned long long>(s.schedule.size()),
                      s.schedule_ok ? 1 : 0);
        write_raw(s, counts);
    }
    std::fflush(s.file);
}

TraceState& trace_state() {
    if (!g_trace.initialized) init_trace(g_trace);
    return g_trace;
}

bool path_exists(const std::string& path) {
    std::error_code error;
    return std::filesystem::exists(std::filesystem::path(path), error);
}

bool maybe_arm(TraceState& s, uint64_t vblank) {
    if (!s.enabled || s.armed) return s.armed;
    if (s.arm_required) {
        if (vblank == s.last_arm_poll_vblank) return false;
        s.last_arm_poll_vblank = vblank;
        if (!path_exists(s.arm_path)) return false;
    }
    s.armed = true;
    s.origin_vblank = vblank;
    s.origin_insn = g_insn_count[0];
    s.origin_set = true;
    char line[256];
    std::snprintf(line, sizeof(line),
                  "# armed vblank=%llu insn9=%llu origin_vblank=%llu origin_insn=%llu",
                  static_cast<unsigned long long>(vblank),
                  static_cast<unsigned long long>(s.origin_insn),
                  static_cast<unsigned long long>(s.origin_vblank),
                  static_cast<unsigned long long>(s.origin_insn));
    write_raw(s, line);
    const uint32_t work = r32(kPlayerWorkGlobal);
    std::snprintf(line, sizeof(line), "# armed_work=0x%08X", work);
    write_raw(s, line);
    write_hex_dump(s, "zone_state_0x022c4560", kZoneStateBase, 0x80u);
    write_hex_dump(s, "game_ctx_0x022c4490", kGameContextBase, 0x60u);
    write_hex_dump(s, "input_0x022503e0", kInputStateBase, 0x20u);
    write_hex_dump(s, "overlay0_bss_tail_0x0236ac40", kOverlayBssProbe, 0x60u);
    if (valid_work_pointer(work))
        write_hex_dump(s, "work", work, kWorkDumpLimit);
    std::fflush(s.file);
    return true;
}

void apply_input_schedule(TraceState& s, uint32_t tick) {
    if (!s.schedule_ok || s.schedule.empty()) return;
    if (s.last_applied_tick == tick) return;
    s.last_applied_tick = tick;
    s.current_buttons =
        buttons_for_tick(s.schedule.data(), s.schedule.size(), tick);
    nds_set_key_mask(keyinput_for_buttons(s.current_buttons));
    ++s.input_writes;
}

void append_signed(std::string& out, const char* prefix, const char* key,
                   int64_t value) {
    char b[96];
    std::snprintf(b, sizeof(b), " %s%s=%lld", prefix, key,
                  static_cast<long long>(value));
    out += b;
}

void append_hex(std::string& out, const char* prefix, const char* key,
                uint64_t value, int width = 8) {
    char b[96];
    std::snprintf(b, sizeof(b), " %s%s=0x%0*llX", prefix, key, width,
                  static_cast<unsigned long long>(value));
    out += b;
}

void append_snapshot(std::string& out, const char* p, const Snapshot& s) {
    append_signed(out, p, "x", s.x);
    append_signed(out, p, "y", s.y);
    append_signed(out, p, "z", s.z);
    append_signed(out, p, "tx", s.tx);
    append_signed(out, p, "ty", s.ty);
    append_signed(out, p, "dx", s.dx);
    append_signed(out, p, "dy", s.dy);
    append_signed(out, p, "dz", s.dz);
    append_signed(out, p, "vx", s.vx);
    append_signed(out, p, "vy", s.vy);
    append_signed(out, p, "ground", s.ground);
    append_signed(out, p, "angle", s.angle);
    append_signed(out, p, "rx", s.rx);
    append_signed(out, p, "ry", s.ry);
    append_signed(out, p, "rz", s.rz);
    append_signed(out, p, "slx", s.slx);
    append_signed(out, p, "sly", s.sly);
    append_signed(out, p, "gr", s.gravity);
    append_signed(out, p, "term", s.terminal);
    append_signed(out, p, "dir", s.direction);
    append_signed(out, p, "cl", s.clamp);
    append_signed(out, p, "hx", s.hitx);
    append_signed(out, p, "hy", s.hity);
    append_signed(out, p, "svx", s.svx);
    append_signed(out, p, "svy", s.svy);
    append_signed(out, p, "svz", s.svz);
    append_hex(out, p, "cf", s.cf);
    append_hex(out, p, "sf", s.sf);
    append_hex(out, p, "st", s.status, 4);
    append_hex(out, p, "tmr", s.timer, 4);
    append_hex(out, p, "h0c", s.hdr0c, 4);
    append_hex(out, p, "d8", s.d8, 4);
    append_hex(out, p, "st68", s.st68);
    append_hex(out, p, "st6c", s.st6c);
    append_hex(out, p, "st70", s.st70);
    append_hex(out, p, "f78", s.f78);
    append_hex(out, p, "f7c", s.f7c);
    append_hex(out, p, "o80", s.o80);
    append_hex(out, p, "p84", s.p84);
    append_hex(out, p, "r88", s.r88);
    append_hex(out, p, "a8c", s.a8c);
    append_hex(out, p, "q124", s.q124);
    append_hex(out, p, "q128", s.q128);
    append_hex(out, p, "q12c", s.q12c);
    append_hex(out, p, "m130", s.m130);
    append_signed(out, p, "char", s.char_id);
    append_signed(out, p, "slot", s.slot);
    append_hex(out, p, "f32c", s.f32c);
    append_hex(out, p, "f330", s.f330);
    append_hex(out, p, "jump_cb", s.jump_cb);
    append_signed(out, p, "v340", s.jump_cb_valid);
    append_hex(out, p, "char_fn", s.char_fn);
    append_hex(out, p, "held", s.held, 4);
    append_hex(out, p, "pressed", s.pressed, 4);
    append_hex(out, p, "w424", s.w424, 4);
    append_hex(out, p, "w426", s.w426, 4);
    append_hex(out, p, "in0", s.in_cur, 4);
    append_hex(out, p, "in2", s.in_prev, 4);
    append_hex(out, p, "in4", s.in_pressed, 4);
    append_hex(out, p, "in6", s.in_released, 4);
    append_hex(out, p, "in8", s.in_held, 4);
    append_hex(out, p, "z0", s.z0, 4);
    append_hex(out, p, "z10", s.z10, 4);
    append_hex(out, p, "z14", s.z14);
    append_hex(out, p, "z18", s.z18);
    append_hex(out, p, "z1c", s.z1c, 2);
    append_hex(out, p, "z1d", s.z1d, 2);
    append_hex(out, p, "z20", s.z20);
    append_hex(out, p, "z24", s.z24);
}

void log_tick(TraceState& s, uint32_t tick, uint64_t vblank, uint64_t insn9,
              bool callback_ran, uint32_t state_arg, const Snapshot& before,
              const Snapshot& after) {
    std::string line = "seq=";
    line += std::to_string(++s.seq);
    line += " tick=" + std::to_string(tick);
    line += " vb=" + std::to_string(vblank);
    line += " ins=" + std::to_string(insn9);
    line += std::string(" cb=") + (callback_ran ? "1" : "0");
    char b[200];
    std::snprintf(b, sizeof(b),
                  " work=0x%08X gate=0x%08X starg=0x%08X pad=0x%03X char=%u slot=%u",
                  r32(kPlayerWorkGlobal), r32(kPlayerWorkGlobal),
                  state_arg, static_cast<unsigned>(s.current_buttons),
                  static_cast<unsigned>(after.char_id),
                  static_cast<unsigned>(after.slot));
    line += b;
    line += " stage=" + s.stage;
    append_snapshot(line, "b_", before);
    append_snapshot(line, "a_", after);
    write_raw(s, line);
    if (s.file) std::fflush(s.file);
}

} // namespace

extern "C" void nds_sonic_player_callback_before(uint32_t work, uint32_t state) {
    nds_sonic_mania_callback_before(work, state);
    TraceState& s = trace_state();
    if (!s.enabled) return;
    ++s.calls_before;
    const uint64_t vblank = nds_event_counts().vblank9;
    const uint32_t current = r32(kPlayerWorkGlobal);
    if (!gate_matches(work, current, state)) {
        ++s.reject_unmatched;
        s.pending = false;
        return;
    }
    const uint32_t state68 = r32(work + 0x68u);
    if (state68 != state) {
        ++s.reject_state;
        s.pending = false;
        return;
    }
    if (!s.armed && !maybe_arm(s, vblank)) return;
    if (!s.armed) return;
    s.pending = true;
    s.pending_snapshot = capture_snapshot(work);
    s.pending_state = state;
    s.pending_vblank = vblank;
    ++s.traced_before;
}

extern "C" void nds_sonic_player_callback_after(uint32_t work) {
    nds_sonic_mania_callback_after(work);
    TraceState& s = trace_state();
    if (!s.enabled) return;
    ++s.calls_after;
    const uint64_t vblank = nds_event_counts().vblank9;
    const uint32_t current = r32(kPlayerWorkGlobal);
    if (!valid_work_pointer(work) || work != current ||
        !valid_work_pointer(current)) {
        ++s.reject_unmatched;
        s.pending = false;
        return;
    }
    const uint32_t state68 = r32(work + 0x68u);
    if (state68 != 0u && !valid_state_pointer(state68)) {
        ++s.reject_state;
        s.pending = false;
        return;
    }
    if (!s.armed && !maybe_arm(s, vblank)) return;
    if (!s.armed) return;
    if (!s.origin_set || vblank < s.origin_vblank) return;
    const uint32_t tick = static_cast<uint32_t>(vblank - s.origin_vblank);
    apply_input_schedule(s, tick);
    const bool callback_ran = s.pending && s.pending_vblank == vblank;
    const Snapshot after = capture_snapshot(work);
    const Snapshot before = callback_ran ? s.pending_snapshot : after;
    const uint32_t state_arg = callback_ran ? s.pending_state : 0u;
    s.pending = false;
    if (callback_ran) ++s.callbacks;
    log_tick(s, tick, vblank, g_insn_count[0], callback_ran, state_arg, before,
             after);
    ++s.traced_after;
}

extern "C" void nds_sonic_player_integrate_after(uint32_t work) {
    nds_sonic_mania_integrate_after(work);
}

extern "C" void nds_sonic_test_stage_character_hook(void) {
    const char* arm = std::getenv("NDS_SONIC_TEST_CHARACTER_ARM");
    if (!arm || !arm[0]) return;
    if (!path_exists(arm)) return;
    const char* text = std::getenv("NDS_SONIC_TEST_CHARACTER");
    if (!text || !text[0]) return;
    char* end = nullptr;
    const long character = std::strtol(text, &end, 10);
    if (end == text || (character != 0 && character != 1)) return;
    constexpr uint32_t kStageCharacterWord = 0x022C4560u;
    const uint32_t word = bus_read_u32(kStageCharacterWord);
    bus_write_u32(kStageCharacterWord,
                  (word & 0xFFFF0000u) | static_cast<uint32_t>(character));
}
