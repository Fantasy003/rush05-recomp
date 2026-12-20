// SPDX-License-Identifier: GPL-3.0-or-later
// Game-free tests for the PC settings physics option, config compatibility,
// saving, and its registration in the real PC Settings menu builder.
#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "recomp_runtime_ui.h"
#include "sonic_pc_settings.h"
#include "sonic_player_mania_runtime.h"
#include "frontend.h"

// Minimal definitions needed by the real sonic_pc_menu.inc translation unit.
namespace {
constexpr int kScreenWidth = 256;
constexpr int kScreenHeight = 192;
int g_test_failures = 0;
unsigned g_style_resets = 0;

void check(bool condition, const char* expression, int line) {
    if (condition) return;
    ++g_test_failures;
    std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
}
#define CHECK(expr) check((expr), #expr, __LINE__)
} // namespace

// The real PC settings menu is included as maintained in frontend.cpp.
#include "sonic_pc_menu.inc"

void sonic_mania_reset_for_style_change() { ++g_style_resets; }

int recomp_runtime_ui_insert_text(RecompRuntimeUi*, const char*) { return 1; }
void recomp_runtime_ui_edit_text(RecompRuntimeUi*, RecompRuntimeUiTextEdit) {}
void recomp_runtime_ui_set_status(RecompRuntimeUi*, const char*) {}

bool nds_parse_ipv4(const std::string& value, uint32_t* out) {
    unsigned a = 0, b = 0, c = 0, d = 0;
    char tail = 0;
    if (std::sscanf(value.c_str(), "%u.%u.%u.%u%c", &a, &b, &c, &d, &tail) != 4)
        return false;
    if (a > 255 || b > 255 || c > 255 || d > 255) return false;
    if (out) *out = (a << 24) | (b << 16) | (c << 8) | d;
    return true;
}

namespace {

using Path = std::filesystem::path;

void write_file(const Path& path, const std::string& contents) {
    std::ofstream out(path, std::ios::trunc | std::ios::binary);
    out << contents;
}

std::string read_file(const Path& path) {
    std::ifstream in(path, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
    // Settings are written in text mode (CRLF on Windows); compare LF text.
    std::string normalized;
    normalized.reserve(text.size());
    for (char c : text) if (c != '\r') normalized.push_back(c);
    return normalized;
}

struct TempFile {
    Path path;
    explicit TempFile(const char* name)
        : path(std::filesystem::current_path() / name) {
        std::error_code error;
        std::filesystem::remove(path, error);
    }
    ~TempFile() {
        std::error_code error;
        std::filesystem::remove(path, error);
    }
};

void test_defaults_and_helpers() {
    const SonicPcPreferences defaults = sonic_pc_defaults();
    CHECK(defaults.physics == kSonicPhysicsOriginal);
    CHECK(kSonicPhysicsOriginal == 0);
    CHECK(kSonicPhysicsManiaStyle == 1);
    CHECK(kSonicPhysicsStyleCount == 2);
    CHECK(std::strcmp(kSonicPhysicsStyleLabels[0], "Original") == 0);
    CHECK(std::strcmp(kSonicPhysicsStyleLabels[1], "Mania-style") == 0);

    g_sonic_pc = defaults;
    CHECK(sonic_physics_style() == kSonicPhysicsOriginal);
    CHECK(sonic_physics_style_for_character(0) == kSonicPhysicsOriginal);
    CHECK(sonic_physics_style_for_character(1) == kSonicPhysicsOriginal);

    g_sonic_pc.physics = kSonicPhysicsManiaStyle;
    CHECK(sonic_physics_style() == kSonicPhysicsManiaStyle);
    // Both playable characters receive the configured style.
    CHECK(sonic_physics_style_for_character(0) == kSonicPhysicsManiaStyle);
    CHECK(sonic_physics_style_for_character(1) == kSonicPhysicsManiaStyle);
    // Out-of-range character slots and stored values fall back to Original.
    CHECK(sonic_physics_style_for_character(-1) == kSonicPhysicsOriginal);
    CHECK(sonic_physics_style_for_character(2) == kSonicPhysicsOriginal);
    g_sonic_pc.physics = 7;
    CHECK(sonic_physics_style() == kSonicPhysicsOriginal);
    CHECK(sonic_physics_style_for_character(0) == kSonicPhysicsOriginal);
    CHECK(sonic_physics_style_for_character(1) == kSonicPhysicsOriginal);
}

void test_older_and_invalid_configs() {
    TempFile file("sonic_pc_settings_test_config.toml");
    // Older config written before the physics key existed.
    write_file(file.path,
        "version = 1\n"
        "screen_mode = 1\n"
        "filter = 2\n"
        "trick_button_jumps = 0\n"
        "battle_local_ip = \"192.168.1.20\"\n");
    g_sonic_pc.physics = kSonicPhysicsManiaStyle; // prove load resets state
    sonic_pc_load(file.path.string());
    CHECK(g_sonic_pc.physics == kSonicPhysicsOriginal);
    CHECK(g_sonic_pc.screen_mode == 1);
    CHECK(g_sonic_pc.filter == 2);
    CHECK(g_sonic_pc.trick_button_jumps == 0);
    CHECK(g_sonic_pc.battle_local_ip == "192.168.1.20");

    // A legacy save upgrades to an explicit Original value.
    CHECK(sonic_pc_save(file.path.string()));
    const std::string upgraded = read_file(file.path);
    CHECK(upgraded.find("\nphysics = 0\n") != std::string::npos);

    const char* invalid_values[] = {
        "-1", "2", "99", "1.5", "\"Mania-style\"", "true", "false", "null"
    };
    for (const char* value : invalid_values) {
        write_file(file.path, std::string("version = 1\nphysics = ") + value +
                                  "\ntrick_button_jumps = 1\n");
        g_sonic_pc.physics = kSonicPhysicsManiaStyle;
        sonic_pc_load(file.path.string());
        CHECK(g_sonic_pc.physics == kSonicPhysicsOriginal);
        CHECK(g_sonic_pc.trick_button_jumps == 1);
    }

    // Unknown config versions keep every default, including Original.
    write_file(file.path, "version = 0\nphysics = 1\n");
    g_sonic_pc.physics = kSonicPhysicsManiaStyle;
    sonic_pc_load(file.path.string());
    CHECK(g_sonic_pc.physics == kSonicPhysicsOriginal);

    // Malformed TOML keeps defaults without throwing out of load().
    write_file(file.path, "version = 1\nphysics = [\n");
    g_sonic_pc.physics = kSonicPhysicsManiaStyle;
    sonic_pc_load(file.path.string());
    CHECK(g_sonic_pc.physics == kSonicPhysicsOriginal);
}

void test_save_roundtrip() {
    TempFile file("sonic_pc_settings_test_save.toml");
    g_sonic_pc = sonic_pc_defaults();
    g_sonic_pc.physics = kSonicPhysicsManiaStyle;
    g_sonic_pc.trick_button_jumps = 0;
    g_sonic_pc.menu_language = 0;
    CHECK(sonic_pc_save(file.path.string()));
    const std::string saved = read_file(file.path);
    CHECK(saved.find("\nphysics = 1\n") != std::string::npos);
    CHECK(saved.find("\ntrick_button_jumps = 0\n") != std::string::npos);

    g_sonic_pc = sonic_pc_defaults();
    CHECK(g_sonic_pc.physics == kSonicPhysicsOriginal);
    sonic_pc_load(file.path.string());
    CHECK(g_sonic_pc.physics == kSonicPhysicsManiaStyle);
    CHECK(g_sonic_pc.trick_button_jumps == 0);
    CHECK(g_sonic_pc.menu_language == 0);
    CHECK(sonic_physics_style() == kSonicPhysicsManiaStyle);
    CHECK(sonic_physics_style_for_character(0) == kSonicPhysicsManiaStyle);
    CHECK(sonic_physics_style_for_character(1) == kSonicPhysicsManiaStyle);

    g_sonic_pc.physics = kSonicPhysicsOriginal;
    CHECK(sonic_pc_save(file.path.string()));
    CHECK(read_file(file.path).find("\nphysics = 0\n") != std::string::npos);
    g_sonic_pc = sonic_pc_defaults();
    sonic_pc_load(file.path.string());
    CHECK(g_sonic_pc.physics == kSonicPhysicsOriginal);
}

const RecompRuntimeUiItem* find_item(const std::vector<RecompRuntimeUiItem>& items,
                                     const char* key) {
    for (const auto& item : items) {
        if (item.key && std::strcmp(item.key, key) == 0) return &item;
    }
    return nullptr;
}

void test_stage_effect_settings() {
    TempFile file("sonic_pc_settings_test_reticle.toml");
    RuntimeMenuState state{};
    state.settings_path = file.path.string();

    write_file(file.path, "version = 1\n");
    sonic_pc_load(file.path.string());
    CHECK(g_sonic_pc.homing_reticle == 0);
    CHECK(g_sonic_pc.generations_style == 0);
    g_sonic_pc.menu_language = 0;
    const auto items = sonic_build_menu_items();
    const auto* item = find_item(items, "sonic.homing_reticle");
    const auto* boost = find_item(items, "sonic.generations_style");
    CHECK(item != nullptr);
    CHECK(boost != nullptr);
    if (!item || !boost) return;
    CHECK(std::strcmp(boost->section, "Gameplay") == 0);
    CHECK(std::strcmp(boost->label, "Generations Style") == 0);
    CHECK(boost->choice_count == 3);
    CHECK(runtime_menu_set_value(&state, boost, SonicGenerationsBoostOnly) == 1);
    CHECK(runtime_menu_set_value(&state, boost, SonicGenerationsAll) == 1);
    CHECK(runtime_menu_set_value(&state, boost, 3) == 0);
    CHECK(std::strcmp(item->section, "Gameplay") == 0);
    CHECK(std::strcmp(item->label, "Homing Reticle") == 0);
    CHECK(item->choice_count == 2);
    CHECK(runtime_menu_set_value(&state, item, 1) == 1);
    CHECK(runtime_menu_set_value(&state, item, 2) == 0);
    CHECK(!state.restart_required);
    runtime_menu_save(&state);
    g_sonic_pc = sonic_pc_defaults();
    sonic_pc_load(file.path.string());
    CHECK(g_sonic_pc.homing_reticle == 1);
    CHECK(g_sonic_pc.generations_style == SonicGenerationsAll);
    CHECK(runtime_menu_set_value(&state, boost, 0) == 1);
    CHECK(g_sonic_pc.generations_style == 0);
    CHECK(runtime_menu_set_value(&state, item, 0) == 1);
    CHECK(g_sonic_pc.homing_reticle == 0);

    write_file(file.path, "version = 1\ngenerations_boost = 1\n");
    sonic_pc_load(file.path.string());
    CHECK(g_sonic_pc.generations_style == SonicGenerationsBoostOnly);
    write_file(file.path, "version = 1\ngenerations_boost = 1\ngenerations_style = 0\n");
    sonic_pc_load(file.path.string());
    CHECK(g_sonic_pc.generations_style == SonicGenerationsOff);
}

void test_menu_registration_and_live_apply() {
    TempFile file("sonic_pc_settings_test_menu.toml");
    RuntimeMenuState state{};
    state.settings_path = file.path.string();

    g_sonic_pc = sonic_pc_defaults();
    g_sonic_pc.menu_language = 0;
    auto items = sonic_build_menu_items();
    const auto* physics = find_item(items, "sonic.physics");
    CHECK(physics != nullptr);
    if (!physics) return;
    CHECK(physics->section && std::strcmp(physics->section, "Gameplay") == 0);
    CHECK(physics->label && std::strcmp(physics->label, "Physics") == 0);
    CHECK(physics->type == RECOMP_RUNTIME_UI_CHOICE);
    CHECK(physics->minimum == 0);
    CHECK(physics->maximum == 1);
    CHECK(physics->step == 1);
    CHECK(physics->choice_count == 2);
    CHECK(physics->choices != nullptr);
    if (physics->choices) {
        CHECK(physics->choices[0] && std::strcmp(physics->choices[0], "Original") == 0);
        CHECK(physics->choices[1] && std::strcmp(physics->choices[1], "Mania-style") == 0);
    }
    CHECK(physics->description &&
          std::strstr(physics->description, "Sonic") != nullptr &&
          std::strstr(physics->description, "Blaze") != nullptr);

    CHECK(sonic_menu_preference("sonic.physics") == &g_sonic_pc.physics);
    CHECK(runtime_menu_is_enabled(&state, physics) == 1);
    int value = -1;
    CHECK(runtime_menu_get_value(&state, physics, &value) == 1 && value == 0);
    g_style_resets = 0;
    CHECK(runtime_menu_set_value(&state, physics, 1) == 1);
    CHECK(g_style_resets == 1);
    CHECK(g_sonic_pc.physics == kSonicPhysicsManiaStyle);
    CHECK(runtime_menu_get_value(&state, physics, &value) == 1 && value == 1);
    CHECK(runtime_menu_set_value(&state, physics, 1) == 1); // same option is a no-op
    CHECK(g_style_resets == 1);
    CHECK(runtime_menu_set_value(&state, physics, 0) == 1);
    CHECK(g_style_resets == 2 && g_sonic_pc.physics == kSonicPhysicsOriginal);
    CHECK(runtime_menu_set_value(&state, physics, 1) == 1);
    CHECK(g_style_resets == 3);
    // Out-of-range values are rejected before touching the preference.
    CHECK(runtime_menu_set_value(&state, physics, 2) == 0);
    CHECK(runtime_menu_set_value(&state, physics, -1) == 0);
    CHECK(g_style_resets == 3);
    CHECK(g_sonic_pc.physics == kSonicPhysicsManiaStyle);
    // Choosing Mania-style does not require a restart or change display state.
    CHECK(state.restart_required == false);
    CHECK(state.frame_rate_changed == false);
    CHECK(state.battle_changed == false);

    runtime_menu_save(&state);
    CHECK(read_file(file.path).find("\nphysics = 1\n") != std::string::npos);
    g_sonic_pc = sonic_pc_defaults();
    sonic_pc_load(file.path.string());
    CHECK(g_sonic_pc.physics == kSonicPhysicsManiaStyle);

    // Spanish menu keeps the Gameplay section translated while option values
    // remain the exact Original / Mania-style labels.
    g_sonic_pc = sonic_pc_defaults();
    g_sonic_pc.menu_language = 1;
    auto spanish_items = sonic_build_menu_items();
    const auto* physics_es = find_item(spanish_items, "sonic.physics");
    CHECK(physics_es != nullptr);
    if (physics_es) {
        CHECK(physics_es->section && std::strcmp(physics_es->section, "Jugabilidad") == 0);
        CHECK(physics_es->label && std::strcmp(physics_es->label, "Fisica") == 0);
        CHECK(physics_es->choices && physics_es->choice_count == 2);
        if (physics_es->choices && physics_es->choice_count == 2) {
            CHECK(std::strcmp(physics_es->choices[0], "Original") == 0);
            CHECK(std::strcmp(physics_es->choices[1], "Mania-style") == 0);
        }
    }
}

} // namespace

int main() {
    test_defaults_and_helpers();
    CHECK(sonic_camera_axis_scale(256, 150) == 384);
    CHECK(sonic_camera_axis_scale(256, 150, 384) == 576);
    CHECK(sonic_camera_axis_scale(256, 150, 448) == 672);
    CHECK(sonic_camera_axis_scale(256, 100, 384) == 384);
    CHECK(sonic_camera_axis_scale(288, 150, 384) == 648);
    test_older_and_invalid_configs();
    test_save_roundtrip();
    test_menu_registration_and_live_apply();
    test_stage_effect_settings();
    if (g_test_failures) {
        std::fprintf(stderr, "sonic_pc_settings_test: %d failure(s)\n", g_test_failures);
        return 1;
    }
    std::printf("sonic_pc_settings_test: all checks passed\n");
    return 0;
}
