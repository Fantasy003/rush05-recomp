// SPDX-License-Identifier: GPL-3.0-or-later
// Pure helpers shared by the player trace hooks and their game-free tests.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace sonic_trace_model {

// Overlay-0 BSS word holding the active player task pointer (verified USA ROM).
inline constexpr uint32_t kPlayerWorkGlobalAddress = 0x0236AC60u;
// Main RAM window (fixed ARM9 and both overlays load inside it).
inline constexpr uint32_t kMainRamBegin = 0x02000000u;
inline constexpr uint32_t kMainRamEnd = 0x02400000u;
// Full validated span of the player task work block read by the trace hook
// (covers byte +1 angle, +0x344 callback, +0x420/+0x422 consumed inputs and
// the +0x500 discovery dump).
inline constexpr uint32_t kPlayerWorkSpan = 0x500u;
// NDS KEYINPUT: active-low keypad bits 0..9 plus the two extra logical button
// bits (10/11) the frontend/runner expose for Boost and Alt. boost.
inline constexpr uint32_t kKeyInputIdle = 0x0FFFu;
inline constexpr uint32_t kKeyInputMask = 0x0FFFu;
// Active-high "pressed" button mask used by input scripts (12 logical buttons).
inline constexpr uint32_t kButtonsMask = 0x0FFFu;

inline bool valid_ram_pointer(uint32_t pointer) {
    return pointer >= kMainRamBegin && pointer < kMainRamEnd &&
           (pointer & 3u) == 0u;
}

inline bool valid_state_pointer(uint32_t pointer) {
    if (pointer == 0u) return false;
    const uint32_t address = pointer & ~1u; // blx accepts a Thumb bit
    return address >= kMainRamBegin && address + 4u <= kMainRamEnd;
}

inline bool valid_callback_pointer(uint32_t pointer) {
    return pointer == 0u || valid_state_pointer(pointer);
}

// Every field read by the trace hook lies inside [work, work + span), so the
// hook validates the whole range once before any dereference.
inline bool valid_work_pointer(uint32_t pointer) {
    return valid_ram_pointer(pointer) && pointer <= kMainRamEnd - kPlayerWorkSpan;
}

inline bool gate_matches(uint32_t work, uint32_t current_player,
                         uint32_t state_pointer) {
    return valid_work_pointer(work) && work == current_player &&
           valid_work_pointer(current_player) &&
           valid_state_pointer(state_pointer);
}

struct InputEvent {
    uint32_t tick = 0;
    uint16_t buttons = 0; // pressed buttons, active-high bits 0..9
};

// Returns the held button mask for a tick; events are sorted by tick and the
// last event at or before `tick` defines the held mask (none before the first).
inline uint16_t buttons_for_tick(const InputEvent* events, std::size_t count,
                                 uint32_t tick) {
    uint16_t buttons = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (events[i].tick > tick) break;
        buttons = events[i].buttons;
    }
    return buttons;
}

// Converts an active-high pressed mask to the raw active-low KEYINPUT value.
inline uint32_t keyinput_for_buttons(uint16_t buttons) {
    return kKeyInputIdle & ~static_cast<uint32_t>(buttons & kButtonsMask);
}

// Parses "<tick> <pressed_mask>" with decimal or 0x-prefixed numbers and an
// optional trailing # comment. Empty/comment lines return false as well; the
// caller distinguishes them by inspecting the first non-space character.
inline bool parse_input_line(const char* line, InputEvent* out) {
    if (!line || !out) return false;
    const char* cursor = line;
    while (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' || *cursor == '\n')
        ++cursor;
    if (*cursor == '\0' || *cursor == '#') return false;
    char* end = nullptr;
    const unsigned long tick = std::strtoul(cursor, &end, 0);
    if (end == cursor || (*end != ' ' && *end != '\t')) return false;
    cursor = end;
    const unsigned long buttons = std::strtoul(cursor, &end, 0);
    if (end == cursor) return false;
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') ++end;
    if (*end != '\0' && *end != '#') return false;
    if (tick > 0xFFFFFFFFul || (buttons & ~static_cast<unsigned long>(kButtonsMask)) != 0ul)
        return false;
    out->tick = static_cast<uint32_t>(tick);
    out->buttons = static_cast<uint16_t>(buttons);
    return true;
}

inline bool input_schedule_sorted(const InputEvent* events, std::size_t count) {
    for (std::size_t i = 1; i < count; ++i) {
        if (events[i].tick < events[i - 1].tick) return false;
    }
    return true;
}

} // namespace sonic_trace_model
