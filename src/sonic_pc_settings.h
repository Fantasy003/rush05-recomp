// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

enum class SonicMenuAction { Up, Down, Left, Right, Confirm, Back, Count };
inline constexpr std::size_t kSonicMenuActionCount =
    static_cast<std::size_t>(SonicMenuAction::Count);

struct SonicPcPreferences {
    int screen_mode = 0;   // 0 NDS, 1 Concentrado
    int window_mode = 0;   // 0 windowed, 1 exclusive, 2 borderless
    int resolution = 0;
    int internal_resolution = 0;
    int filter = 0;
    int border = 0;        // 0 original, 1 black, 2 graphite frame
    int menu_language = 1; // 0 English, 1 Spanish
    int game_language = 0;
    int aspect_mode = 0;   // 0 original, 1 16:9, 2 21:9
    int frame_rate = 1;    // 0 = 30, 1 = native (~60), 2 = 120
    int vsync = 0;
    int renderer_backend = 0; // Automatic, software, OpenGL compute.
    int audio_output = 0;     // Stereo, mono.
    int audio_volume = 100;
    int dual_monitors = 0;
    int dual_monitors_inverted = 0;
    int performance_governor = 1;
    int trick_button_jumps = 1;
    int physics = 0;       // 0 Original, 1 Mania-style (Sonic and Blaze)
    int continuous_camera = 0;
    int centralize_camera = 1;
    int camera_fov = 0;
    int homing_reticle = 0;
    int generations_style = 0;
    int battle_role = 0;   // 0 offline, 1 host, 2 join
    std::string battle_local_ip;
    std::string battle_peer_ip;
    std::array<int,12> keys{};
    std::array<int,12> buttons{};
    std::array<int,kSonicMenuActionCount> menu_keys{};
    std::array<int,kSonicMenuActionCount> menu_buttons{};
    int hd_textures = 0;
    int hud_inset = 2;
    int lcd_gap = 0;
    int lcd_layout = 0; // Automatic, stacked, side by side.
};
inline constexpr std::array<uint16_t, 8> kSonicRasterHeights{
    192, 240, 480, 560, 720, 1080, 1440, 2160
};
inline constexpr std::array<int, 5> kSonicHudInsets{0, 8, 16, 24, 32};
inline constexpr std::array<int, 5> kSonicLcdGaps{0, 8, 16, 32, 64};
inline constexpr std::array<int, 3> kSonicDisplayRates{30, 60, 120};
inline constexpr int kSonicPhysicsOriginal = 0;
inline constexpr int kSonicPhysicsManiaStyle = 1;
inline constexpr int kSonicPhysicsStyleCount = 2;
inline constexpr const char* kSonicPhysicsStyleLabels[kSonicPhysicsStyleCount] = {
    "Original", "Mania-style"
};
// The physics option applies to both playable characters (0 Sonic, 1 Blaze).
inline constexpr int kSonicPlayableCharacterCount = 2;
inline constexpr int kSonicMaxVolume = 100;
inline constexpr int kSonic720pPreset = 4;
inline constexpr std::array<uint16_t, 3> kSonicAspectWidths{256, 342, 448};
struct SonicAspectRatio { int width, height; };
inline constexpr std::array<SonicAspectRatio, 3> kSonicAspectRatios{{{4, 3}, {16, 9}, {21, 9}}};
extern SonicPcPreferences g_sonic_pc;
inline int sonic_physics_style() {
    const int style = g_sonic_pc.physics;
    return style >= 0 && style < kSonicPhysicsStyleCount ? style : kSonicPhysicsOriginal;
}
inline int sonic_physics_style_for_character(int character) {
    if (character < 0 || character >= kSonicPlayableCharacterCount)
        return kSonicPhysicsOriginal;
    return sonic_physics_style();
}
inline int sonic_texture_raster_preset() {
    return g_sonic_pc.hd_textures && g_sonic_pc.internal_resolution < kSonic720pPreset
        ? kSonic720pPreset : g_sonic_pc.internal_resolution;
}
inline constexpr int sonic_camera_fov_percent(int choice) {
    return 100 + 10 * choice;
}
enum SonicGenerationsStyle { SonicGenerationsOff, SonicGenerationsBoostOnly, SonicGenerationsAll };
inline constexpr int kSonicCameraFovMaxChoice = 5;
inline constexpr uint16_t sonic_camera_axis_scale(uint16_t native, int percent,
                                                  uint16_t raster = 256) {
    const auto scale = (int64_t{native} * percent * raster + 12800) / 25600;
    return static_cast<uint16_t>(scale < 0x8000 ? scale : 0x7fff);
}
SonicPcPreferences sonic_pc_defaults();
void sonic_pc_load(const std::string& path);
bool sonic_pc_save(const std::string& path);
void sonic_pc_mix_audio(int16_t* samples, std::size_t frames, bool mono, int volume);
bool sonic_pc_battle_ipv4(const std::string& value, uint32_t* address = nullptr);
bool sonic_pc_bind_key(unsigned action, int scancode);
bool sonic_pc_bind_button(unsigned action, int button);
bool sonic_pc_bind_menu_key(unsigned action, int scancode);
bool sonic_pc_bind_menu_button(unsigned action, int button);
unsigned sonic_pc_key_mask(int scancode);
unsigned sonic_pc_button_mask(int button);
SonicMenuAction sonic_pc_menu_key_action(int scancode);
SonicMenuAction sonic_pc_menu_button_action(int button);
// The published frame's main engine is only followed during a live player task.
// Menus and unknown scenes retain both LCDs, including their touch controls.
int sonic_pc_focus_screen(bool enabled, bool player_active, int published_main_screen);
std::string sonic_pc_settings_path(const std::string& runtime_settings_path);
