// SPDX-License-Identifier: GPL-3.0-or-later
// Game-free tests for the pure helpers used by the player trace hooks.
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "sonic_player_trace_model.h"

namespace {
int g_failures = 0;
void check(bool condition, const char* expression, int line) {
    if (condition) return;
    ++g_failures;
    std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
}
#define CHECK(expr) check((expr), #expr, __LINE__)
} // namespace

int main() {
    using namespace sonic_trace_model;

    CHECK(kPlayerWorkGlobalAddress == 0x0236AC60u);
    CHECK(valid_ram_pointer(0x02000000u));
    CHECK(valid_ram_pointer(0x022B4574u));
    CHECK(valid_ram_pointer(0x023FFFFCu));
    CHECK(!valid_ram_pointer(0));
    CHECK(!valid_ram_pointer(0x01FFFFFCu));
    CHECK(!valid_ram_pointer(0x02400000u));
    CHECK(!valid_ram_pointer(0x022B4575u)); // unaligned
    CHECK(!valid_ram_pointer(0x03000000u)); // ARM7 WRAM, not main RAM

    // The hook validates the full 0x500-byte work span before any read.
    CHECK(kPlayerWorkSpan == 0x500u);
    CHECK(valid_work_pointer(0x020907C0u));
    CHECK(valid_work_pointer(0x023FFB00u));  // last aligned pointer with full span
    CHECK(!valid_work_pointer(0x023FFB04u)); // span would cross RAM end
    CHECK(!valid_work_pointer(0x02400000u));
    CHECK(!valid_work_pointer(0x020907C2u)); // unaligned

    CHECK(valid_state_pointer(0x0206C3D0u));
    CHECK(valid_state_pointer(0x0206C3D1u)); // Thumb bit stripped by blx
    CHECK(valid_state_pointer(0x022C7000u)); // overlay-0 callback
    CHECK(!valid_state_pointer(0u));
    CHECK(!valid_state_pointer(0x02400000u));
    CHECK(!valid_state_pointer(0x023FFFFEu)); // 4-byte word would cross end
    CHECK(valid_callback_pointer(0u));        // optional callback may be null
    CHECK(valid_callback_pointer(0x02012345u));
    CHECK(!valid_callback_pointer(0x01000000u));

    const uint32_t work = 0x022D0000u;
    const uint32_t state = 0x022C8000u;
    CHECK(gate_matches(work, work, state));
    CHECK(!gate_matches(0u, 0u, state));
    CHECK(!gate_matches(work, 0x022D0040u, state)); // different task
    CHECK(!gate_matches(0x022D0002u, 0x022D0002u, state));
    CHECK(!gate_matches(work, work, 0u));
    CHECK(!gate_matches(work, 0u, state));
    CHECK(!gate_matches(0x023FFB04u, 0x023FFB04u, state)); // full span invalid
    CHECK(gate_matches(0x023FFB00u, 0x023FFB00u, state));

    const InputEvent schedule[] = {
        {0u, 0x000u},
        {10u, 0x010u}, // Right
        {20u, 0x011u}, // Right + A
        {30u, 0x018u}, // Right + Start
        {40u, 0x000u},
    };
    constexpr std::size_t count = sizeof(schedule) / sizeof(schedule[0]);
    CHECK(input_schedule_sorted(schedule, count));
    CHECK(buttons_for_tick(schedule, count, 0u) == 0x000u);
    CHECK(buttons_for_tick(schedule, count, 9u) == 0x000u);
    CHECK(buttons_for_tick(schedule, count, 10u) == 0x010u);
    CHECK(buttons_for_tick(schedule, count, 19u) == 0x010u);
    CHECK(buttons_for_tick(schedule, count, 20u) == 0x011u);
    CHECK(buttons_for_tick(schedule, count, 35u) == 0x018u);
    CHECK(buttons_for_tick(schedule, count, 40u) == 0x000u);
    CHECK(buttons_for_tick(schedule, count, 0xFFFFFFFFu) == 0x000u);
    CHECK(buttons_for_tick(nullptr, 0u, 10u) == 0x000u);

    CHECK(keyinput_for_buttons(0x000u) == 0x0FFFu);
    CHECK(keyinput_for_buttons(0x001u) == 0x0FFEu); // A
    CHECK(keyinput_for_buttons(0x008u) == 0x0FF7u); // Start
    CHECK(keyinput_for_buttons(0x010u) == 0x0FEFu); // Right
    CHECK(keyinput_for_buttons(0x100u) == 0x0EFFu); // R (boost)
    CHECK(keyinput_for_buttons(0x200u) == 0x0DFFu); // L
    CHECK(keyinput_for_buttons(0x03FFu) == 0x0C00u); // physical ten buttons
    CHECK(keyinput_for_buttons(0x0400u) == 0x0BFFu); // logical Boost bit
    CHECK(keyinput_for_buttons(0x0800u) == 0x07FFu); // logical Alt. boost bit
    CHECK(keyinput_for_buttons(0x0FFFu) == 0x0000u); // all twelve logical buttons
    CHECK(keyinput_for_buttons(0xFFFFu) == 0x0000u); // high bits masked

    InputEvent parsed{};
    CHECK(parse_input_line("0 0", &parsed) && parsed.tick == 0u && parsed.buttons == 0u);
    CHECK(parse_input_line("120 0x11 # jump right", &parsed) &&
          parsed.tick == 120u && parsed.buttons == 0x011u);
    CHECK(parse_input_line("  7\t0x200\r", &parsed) &&
          parsed.tick == 7u && parsed.buttons == 0x200u);
    CHECK(parse_input_line("8 0x410", &parsed) &&
          parsed.tick == 8u && parsed.buttons == 0x410u);
    CHECK(parse_input_line("9 0x810", &parsed) &&
          parsed.tick == 9u && parsed.buttons == 0x810u);
    CHECK(!parse_input_line("0 0x1000", &parsed)); // beyond twelve logical buttons
    CHECK(!parse_input_line("12 0x10 extra", &parsed));
    CHECK(!parse_input_line("12", &parsed));
    CHECK(!parse_input_line("tick buttons", &parsed));
    CHECK(!parse_input_line("# comment", &parsed));
    CHECK(!parse_input_line("", &parsed));
    CHECK(!parse_input_line(nullptr, &parsed));

    const InputEvent unsorted[] = {{5u, 0x001u}, {2u, 0x002u}};
    CHECK(!input_schedule_sorted(unsorted, 2u));
    CHECK(input_schedule_sorted(unsorted, 1u));

    // Truncate at the first event that moves past the requested tick.
    const InputEvent stopped[] = {
        {0u, 0x001u}, {3u, 0x002u}, {100u, 0x004u}, {50u, 0x008u}
    };
    CHECK(buttons_for_tick(stopped, 4u, 2u) == 0x001u);
    CHECK(buttons_for_tick(stopped, 4u, 3u) == 0x002u);

    if (g_failures) {
        std::fprintf(stderr, "sonic_player_trace_model_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("sonic_player_trace_model_test: all checks passed\n");
    return 0;
}
