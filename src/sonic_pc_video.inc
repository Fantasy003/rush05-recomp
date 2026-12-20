// SPDX-License-Identifier: GPL-3.0-or-later
enum class SonicScene {
    Other,
    Gameplay,
    BossBattle,
    BossVictory,
    StageIntro,
    StageReady,
    BossEntry,
    BossTransition,
    Results,
    Selection,
    ZoneMap,
    ZoneDialog,
    ZonePause,
    ZoneActSelect,
    MainMenu,
    Options,
    CharacterSelect,
    PublisherSplash,
    OpeningAnimation,
    TitleScreen,
    SpecialStageIntro,
    SpecialStagePlay,
    SpecialStageEmeralds,
};

uint32_t sonic_arm9_word(uint32_t address) {
    std::array<uint8_t, 4> bytes{};
    bus_debug_copy(9, address, bytes.data(), bytes.size());
    return uint32_t{bytes[0]} | (uint32_t{bytes[1]} << 8) |
        (uint32_t{bytes[2]} << 16) | (uint32_t{bytes[3]} << 24);
}

SonicScene sonic_current_scene(uint32_t* scene_work = nullptr, bool* stage_paused = nullptr) {
    if (stage_paused) *stage_paused = false;
    // The supported USA revision uses a 256-entry ARM9 task pool.
    // Match both callbacks for tasks in shared overlays. Character select
    // keeps one destructor while swapping its update during menu transitions.
    constexpr struct {
        uint32_t first_update;
        uint32_t last_update;
        uint32_t destroy;
        SonicScene scene;
    } scene_tasks[] = {
        // This overlay task owns the model archive for the boss ascent/descent movie.
        {0x022e04bcu, 0x022e04bcu, 0x022e0588u, SonicScene::BossTransition},
        {0x02047ecdu, 0x02047ecdu, 0x02047d2du, SonicScene::Results},
        {0x02358525u, 0x02359625u, 0x02359d15u, SonicScene::CharacterSelect}, // character select
        {0x022d8c45u, 0x022d8c45u, 0x022d8c31u, SonicScene::MainMenu}, // main menu and Battle Play
        {0x022ce29du, 0x022ce29du, 0x022ce219u, SonicScene::Options},
        {0x022e83bdu, 0x022e83bdu, 0x022e8379u, SonicScene::ZoneMap}, // zone map
        {0x022e0f09u, 0x022e129du, 0x022e0ee1u, SonicScene::ZoneActSelect},
        {0x022e8d61u, 0x022e901du, 0x022e8d5du, SonicScene::ZonePause},
        {0x022eb5d1u, 0x022eb5d1u, 0x022ebe99u, SonicScene::Selection}, // Time Attack select
        {0x022cf5d5u, 0x022cf689u, 0x022cf899u, SonicScene::PublisherSplash},
        {0x022d5c31u, 0x022d6379u, 0x022d682du, SonicScene::OpeningAnimation},
        // 0x022d49a1 owns the title artwork during the exit fade.
        {0x022d49a1u, 0x022d4c29u, 0x022d4d69u, SonicScene::TitleScreen},
    };
    constexpr unsigned task_stride = 0x1c;
    const uint8_t act = bus_debug_read8(9, 0x022c457du);
    const bool boss_timer_stopped = act == 2 &&
        !(bus_debug_read8(9, 0x022c4578u) & 1u);
    std::array<uint8_t, 256 * task_stride> tasks;
    bus_debug_copy(9, 0x022b49a8u, tasks.data(), tasks.size());
    const auto read_task_word = [&](unsigned offset) {
        uint32_t value = 0;
        for (unsigned byte = 0; byte < 4; ++byte)
            value |= uint32_t{tasks[offset + byte]} << (byte * 8);
        return value;
    };
    bool player = false;
    bool stage_intro = false;
    bool boss_epilogue = false;
    bool zone_pause = false;
    uint32_t world_map_work = 0;
    SonicScene special_scene = SonicScene::Other;
    SonicScene overlay_scene = SonicScene::Other;
    uint32_t overlay_work = 0;
    for (unsigned task = 0; task < tasks.size(); task += task_stride) {
        const uint32_t update = read_task_word(task + 0x08);
        // The Special Stage stores its work in shared pointers. The finish
        // callback remains live while the successful result fades out.
        const bool active = !(read_task_word(task + 0x14) & 1u);
        if ((update == 0x0230b658u || update == 0x0230bbd8u || update == 0x0230bc70u) &&
            active && read_task_word(task + 0x0c) == 0 &&
            read_task_word(task + 0x18) == 0x5000u) {
            if (update == 0x0230b658u) {
                special_scene = SonicScene::SpecialStageIntro;
                if (scene_work) *scene_work = sonic_arm9_word(0x0231f5c0u);
            } else {
                const uint32_t result = sonic_arm9_word(0x0231f5bcu);
                const bool result_live = result >= 0x02000000u &&
                    result <= 0x023ff428u && !(result & 3u);
                // The success cutscene initializes this counter after
                // the emerald pose. Failed attempts leave it at -1.
                const uint32_t wheel_frame = result_live
                    ? sonic_arm9_word(result + 0xbd4u) : ~0u;
                special_scene = wheel_frame <= 0x302u ? SonicScene::SpecialStageEmeralds
                                                      : SonicScene::SpecialStagePlay;
            }
            continue;
        }
        const bool stage_object = (update & ~1u) == 0x0206c3d0u;
        const bool intro_controller = update == 0x0205ec5cu;
        const bool victory_cutscene = boss_timer_stopped && update == 0x020486b9u;
        const uint32_t destroy = read_task_word(task + 0x0c);
        if (stage_paused && active && update == 0x020556a4u && destroy == 0x02055878u)
            *stage_paused = true;
        const auto* match = std::find_if(std::begin(scene_tasks), std::end(scene_tasks),
            [update](const auto& entry) {
                return entry.first_update <= update && update <= entry.last_update;
            });
        if (!stage_object && !intro_controller && !victory_cutscene &&
            match == std::end(scene_tasks)) continue;
        const uint32_t data = read_task_word(task + 0x10);
        if (data < 0x02000000u || data >= 0x02400000u || (data & 3u)) continue;
        if (stage_object) {
            player = true;
        } else if (intro_controller) {
            // The stage intro sets this flag in the same routine that
            // restores the player actions and starts the stage timer.
            if (data <= 0x023ffb74u && destroy == 0x0205eb68u &&
                !(bus_debug_read8(9, data + 0x48bu) & 0x20u))
                stage_intro = true;
        } else if (victory_cutscene) {
            boss_epilogue |= destroy == 0x02048731u;
        } else if (destroy == match->destroy) {
            if (match->scene == SonicScene::BossTransition) {
                if (scene_work) *scene_work = data;
                return match->scene;
            }
            if (active && (match->scene == SonicScene::ZoneActSelect ||
                match->scene == SonicScene::Options))
                return match->scene;
            if (match->scene == SonicScene::Options) continue;
            if (match->scene == SonicScene::ZonePause) {
                zone_pause |= active;
                continue;
            }
            if (match->scene == SonicScene::ZoneMap) world_map_work = data;
            if (overlay_scene == SonicScene::Other) {
                overlay_scene = match->scene;
                overlay_work = data;
            }
        }
    }
    if (zone_pause) {
        if (scene_work) *scene_work = world_map_work;
        return SonicScene::ZonePause;
    }
    if (overlay_scene != SonicScene::Other) {
        if (scene_work) *scene_work = overlay_work;
        // The world map leaves dialogue tasks allocated while Sonic walks.
        // The guest enables its text and dialogue backing layers for the
        // duration of the conversation, including the space between pages.
        if (overlay_scene == SonicScene::ZoneMap &&
            (nds_gpu2d_read(0x04000000u, 4) & 0x0600u) == 0x0600u &&
            nds_gpu2d_read(0x0400000au, 2) == 0x4604u)
            return SonicScene::ZoneDialog;
        return overlay_scene;
    }
    if (special_scene != SonicScene::Other) return special_scene;
    if (boss_epilogue) return SonicScene::BossVictory;
    if (!stage_intro && !player) return SonicScene::Other;
    // Regular zones use acts 0 and 1 for the "On Your Mark" intro.
    if (stage_intro) {
        if (act == 2) return SonicScene::BossEntry;
        if (act < 2 && bus_debug_read8(9, 0x022c457cu) < 7) return SonicScene::StageReady;
        return SonicScene::StageIntro;
    }
    if (act != 2) return SonicScene::Gameplay;
    // The defeat sequence stops the stage timer before the results task starts.
    return boss_timer_stopped ? SonicScene::BossVictory : SonicScene::BossBattle;
}

// In the USA stage overlay, the same camera task tracks both LCDs and
// chooses between linked and independent views. In independent mode the
// game's own tile streamer, geometry and HUD use engine A's current camera.
class SonicContinuousCamera {
    static constexpr uint32_t camera = 0x0236aad8u;
    static constexpr uint32_t secondary = camera + 0x64u;
    static constexpr uint32_t task_slot = 0x0236aab4u;
    static constexpr uint32_t flags = camera + 0xc8u;
    static constexpr uint32_t previous_flags = flags + 4u;
    static constexpr uint32_t lcd_power = 0x04000304u;
    static constexpr uint32_t linked = 1u;
    static constexpr uint32_t pending_switch = 0x200u;
    static constexpr uint32_t target_byte = 0xffu << 16;
    // Linked, inverted, independent, pending switch and pending LCD.
    static constexpr uint32_t mode_bits = 0x607u;
    static constexpr uint32_t independent = 4u;
    uint32_t task_ = 0;
    uint32_t work_ = 0;
    uint32_t saved_mode_ = 0;
    uint32_t secondary_target_ = 0;
    uint32_t secondary_anchor_x_ = 0;
    uint32_t secondary_anchor_y_ = 0;
    uint32_t saved_separation_x_ = 0;
    uint32_t saved_separation_y_ = 0;
    uint16_t saved_lcd_ = 0;
    bool pending_leaf_storm_return_ = false;
    static inline int fov_percent_ = 100;
    static inline bool center_enabled_ = false;
    static inline bool wider_view_ = false;
    static inline uint16_t render_width_ = 256;
    static inline bool render_origin_valid_ = false;
    static inline bool native_camera_phase_ = false;
    static inline std::array<uint32_t, 4> native_origins_{};
    static inline std::array<uint32_t, 4> render_origins_{};
    static constexpr std::array<uint32_t, 4> origin_fields{
        camera + 4u, camera + 8u, secondary + 4u, secondary + 8u,
    };

    static bool independent_stage_view() {
        return (sonic_arm9_word(flags) & (linked | independent)) == independent;
    }

    static uint16_t halfword(uint32_t address) {
        return static_cast<uint16_t>(sonic_arm9_word(address & ~3u) >>
            (8u * (address & 3u)));
    }
    // Camera scale is world pixels per LCD pixel.
    static inline std::array<uint16_t, 4> native_scales_{};
    static inline std::array<uint16_t, 4> applied_scales_{};
    static constexpr std::array<uint32_t, 4> scale_fields{
        camera + 0x1eu, camera + 0x20u, secondary + 0x1eu, secondary + 0x20u,
    };
    static constexpr std::array<int, 2> lcd_extent{256, 192};

    static unsigned stage_event_type(uint32_t event) {
        if (event < 0x02000000u || event > 0x023ffff8u || (event & 1u)) return 0;
        return halfword(event + 2u);
    }

    static uint32_t mirage_ride() {
        if (render_width_ <= 256 || bus_debug_read8(9, 0x022c457cu) != 2u ||
            !independent_stage_view()) return 0;
        const uint32_t ride = sonic_arm9_word(0x0236a2fcu);
        return ride >= 0x02000000u && ride <= 0x023ffbd4u && !(ride & 3u) &&
            sonic_arm9_word(ride + 0x68u) == 0x02319c34u ? ride : 0;
    }

    static bool mirage_drop_event(unsigned type) {
        return type == 0x14u || type == 0x15u || type == 0x92u;
    }

    static unsigned piston_event_type(uint32_t event) {
        const unsigned id = stage_event_type(event);
        return id == 0xa0u || id == 0xa1u ? id : 0;
    }

    static uint32_t current_piston() {
        const uint32_t task = sonic_arm9_word(0x022b4574u);
        if (task < 0x022b49a8u || task >= 0x022b49a8u + 256u * 0x1cu ||
            sonic_arm9_word(task + 12u) != 0x02312954u) return 0;
        const uint32_t object = sonic_arm9_word(task + 16u);
        return object >= 0x02000000u && object <= 0x023ffd60u && !(object & 3u) ? object : 0;
    }

    static void write_scale(size_t index, uint16_t value) {
        if (halfword(scale_fields[index]) != value)
            bus_device_write16(9, scale_fields[index], value);
    }

    static bool valid_task(uint32_t task, uint32_t update, uint32_t destroy) {
        constexpr uint32_t pool = 0x022b49a8u;
        return task >= pool && task < pool + 256u * 0x1cu &&
            (task - pool) % 0x1cu == 0 &&
            sonic_arm9_word(task + 8u) == update &&
            sonic_arm9_word(task + 12u) == destroy &&
            !(sonic_arm9_word(task + 20u) & 1u);
    }

    static void write(uint32_t address, uint32_t value) {
        if (sonic_arm9_word(address) != value)
            bus_device_write32(9, address, value);
    }

    static void refresh_object_loader(bool continuous, bool rescan = false) {
        constexpr uint32_t event_task_slot = 0x0236aa90u;
        constexpr uint32_t linked_update = 0x0233545cu;
        constexpr uint32_t independent_update = 0x023353dcu;
        constexpr uint32_t initial_scan = 0x023354acu;
        const uint32_t task = sonic_arm9_word(event_task_slot);
        if (!valid_task(task, 0x02335554u, 0x023355acu)) return;
        const uint32_t work = sonic_arm9_word(task + 16u);
        if (work < 0x02000000u || work >= 0x02400000u || (work & 3u)) return;
        // The object task picks its scan bounds once. Its initializer fills the
        // new view and margins, then installs the matching incremental update.
        const uint32_t update = sonic_arm9_word(work);
        if (update == (continuous ? linked_update : independent_update) ||
            (rescan && update == independent_update))
            write(work, initial_scan);
    }

    static void update_render_scales(int percent, uint16_t output_width) {
        // The guest bounds tile uploads to 64 columns independently of
        // the camera. The compositor supplies authored tiles only outside
        // the uploaded region, so the view can exceed that row width.
        for (size_t horizontal = 0; horizontal < native_scales_.size(); horizontal += 2) {
            applied_scales_[horizontal] =
                sonic_camera_axis_scale(native_scales_[horizontal], percent, output_width);
            applied_scales_[horizontal + 1] =
                sonic_camera_axis_scale(native_scales_[horizontal + 1], percent);
        }
        nds_gpu3d_set_guest_wide_projection(output_width > 256);
        nds_gpu3d_set_stage_view_scale(applied_scales_[0], applied_scales_[1]);
    }

    void apply_fov(int percent, uint16_t output_width = 256) {
        const bool changed = percent != fov_percent_ || output_width != render_width_;
        if (!changed && (native_camera_phase_ || !wider_view_)) return;
        for (size_t i = 0; i < native_scales_.size(); ++i) {
            const uint16_t current = halfword(scale_fields[i]);
            if (!wider_view_ || current != applied_scales_[i]) native_scales_[i] = current;
        }
        update_render_scales(percent, output_width);
        for (size_t i = 0; i < scale_fields.size(); ++i) write_scale(i, applied_scales_[i]);
        if (changed) {
            render_origin_valid_ = false;
            refresh_object_loader(true, true);
        }
        fov_percent_ = percent;
        render_width_ = output_width;
        wider_view_ = percent > 100 || output_width > 256;
    }

    void reset() {
        nds_gpu2d_clear_sonic_stage_origin();
        nds_gpu3d_set_stage_view_scale(256u, 256u);
        if (render_width_ > 256) nds_gpu3d_set_guest_wide_projection(false);
        render_width_ = 256;
        task_ = 0;
        fov_percent_ = 100;
        center_enabled_ = false;
        wider_view_ = false;
        render_origin_valid_ = false;
        native_camera_phase_ = false;
    }

    static void route(uint16_t top_bit) {
        const uint16_t power = nds_powercontrol9();
        const uint16_t next = (power & 0x7fffu) | top_bit;
        if (next != power) bus_device_write16(9, lcd_power, next);
    }

public:
    ~SonicContinuousCamera() { reset(); }

    static uint16_t world_sprite_scale(unsigned axis, uint16_t original, uint32_t draw_flags) {
        // The sprite routine also draws screen-space particles and UI.
        if (!wider_view_ || (draw_flags & 0x2080u) || !independent_stage_view())
            return original;
        const unsigned scale = halfword(camera + 0x1eu + 2u * axis);
        if (scale <= 256u) return original;
        return static_cast<uint16_t>((unsigned(original) * 256u + scale / 2u) / scale);
    }

    static uint16_t object_cull_scale(unsigned axis, uint16_t original) {
        if (!wider_view_ || !independent_stage_view())
            return original;
        // The ARM9 culler decodes this operand as 512 minus the view scale.
        // Keep its native object bounds and margins, but give it the exact
        // world extent from the camera. The renderer still uses the inverse.
        const int scale = halfword(camera + 0x1eu + 2u * axis);
        return scale >= 256 ? static_cast<uint16_t>(512 - scale) : original;
    }

    static uint32_t steam_sprite_position(uint32_t value, unsigned axis,
                                          uint32_t camera_index, uint32_t animator_group) {
        if (camera_index || render_width_ <= 256 || !independent_stage_view() ||
            bus_debug_read8(9, 0x022c457cu) != 4u)
            return value;
        const int overscan = (render_width_ - 256) / 2;
        if (animator_group < 0x0200020cu || animator_group > 0x023fff64u ||
            sonic_arm9_word(animator_group + 0x98u) != 2u)
            return axis ? value : value - static_cast<uint32_t>(overscan);

        // The left-facing outlet's mouth is at (-25, 2) from the object
        // anchor. The guest supplies (-24, 0) before this effect is drawn.
        // Project the narrow end of the plume through the same camera as
        // the valve and cancel the compositor's non-affine OBJ centering.
        const int32_t mouth = static_cast<int32_t>(value) + (axis ? 2 : -1);
        const int raster_extent = axis ? 256 : render_width_;
        const int origin = axis ? 0 : overscan;
        const int scale = applied_scales_[axis] ? applied_scales_[axis] : raster_extent;
        return static_cast<uint32_t>(int64_t{mouth} * raster_extent / scale - origin);
    }

    static uint32_t segment_cull_limit(unsigned axis, uint32_t original) {
        if (!wider_view_ || !independent_stage_view()) return original;
        // The shaft and spiral segments use a separate fixed-size visibility test.
        // Extend its far edge by the additional world pixels, retaining the margin.
        const int scale = halfword(scale_fields[axis]);
        return original + std::max(0, scale - 256) * lcd_extent[axis] / 256;
    }

    static void prepare_segment_sprite(uint32_t object, uint32_t animator) {
        if (!wider_view_ || !independent_stage_view() ||
            object < 0x02000000u || object > 0x023ffd64u || (object & 3u) ||
            animator != object + 0x19cu || sonic_arm9_word(object + 0x68u) != 0x02322fd0u)
            return;

        // The shaft and spiral billboards have an upright sprite plane. Their
        // draw routine multiplies it in place, so old zoomed saves can contain
        // a shrunken plane even after the shared scale has returned to 256.
        constexpr uint32_t unit = 0x1000u;
        const uint32_t matrix = animator + 0x24u;
        if (sonic_arm9_word(matrix + 0x20u) != unit) return;
        for (uint32_t offset : {4u, 8u, 12u, 20u, 24u, 28u})
            if (sonic_arm9_word(matrix + offset)) return;
        write(matrix, unit);
        write(matrix + 0x10u, unit);
    }

    static uint32_t piston_cull_extent(bool below, uint32_t original, uint32_t object) {
        if (!wider_view_ || !independent_stage_view() || !object || current_piston() != object)
            return original;
        const uint32_t event = sonic_arm9_word(object + 0x1e0u);
        if (piston_event_type(event) != (below ? 0xa0u : 0xa1u)) return original;
        const int pieces = static_cast<int8_t>(bus_debug_read8(9, event + 6u));
        if (pieces <= 0) return original;

        // The piston task is anchored at the moving head, but its shaft is
        // drawn as 64-pixel pieces starting 60 pixels away in one direction.
        // Keep the task alive while that shaft intersects the view.
        const int reach = 60 + (pieces - 1) * 64 + 32;
        const int32_t bound = static_cast<int32_t>(original);
        return static_cast<uint32_t>(below ? std::max(bound, reach) : std::min(bound, -reach));
    }

    static uint32_t piston_scan_flags(uint32_t flags, uint32_t event) {
        if (!flags || !wider_view_ || !independent_stage_view()) return flags;
        // A moving camera can carry these events past the loader's edge
        // band. The caller has already checked the current bounds and whether
        // a live task owns the entry. Free entries can spawn inside the view.
        const unsigned type = stage_event_type(event);
        constexpr unsigned waterPalaceEnemy = 0x8fu;
        if (mirage_drop_event(type) && mirage_ride()) return 0;
        return type == waterPalaceEnemy || type == 0xa0u || type == 0xa1u ? 0 : flags;
    }

    static uint32_t mirage_drop_bound(uint32_t bound, uint32_t event, bool top) {
        if (event > 0x023ffff4u) return bound;
        const unsigned type = stage_event_type(event);
        if (!mirage_drop_event(type)) return bound;
        const uint32_t ride = mirage_ride();
        if (!ride) return bound;
        const int32_t world_bound = static_cast<int32_t>(bound);
        const int32_t origin = static_cast<int32_t>(sonic_arm9_word(ride + (top ? 0x14u : 0x10u))) >> 8;
        // Re-evaluate each drop as the platform approaches. The placement's
        // constructor still enforces its authored minimum distance and delay.
        if (top) return std::min(world_bound, std::max(0, origin - 544));
        int32_t lead = lcd_extent[0];
        if (type == 0x92u) {
            // Short-fuse rocks enter later so they reach the deck instead
            // of clearing the front edge before the platform arrives.
            const int32_t delay = bus_debug_read8(9, event + 9u);
            lead = std::min(lead, 155 + 4 * delay / 5);
        }
        return std::min(world_bound, origin + lead);
    }

    static uint32_t altitude_wall_sprite_x(uint32_t x, uint32_t animator) {
        if (render_width_ <= 256 || bus_debug_read8(9, 0x022c457cu) != 5u) return x;
        const uint32_t task = sonic_arm9_word(0x022b4574u);
        if (!valid_task(task, 0x0206c3d0u, 0x023265d8u)) return x;
        const uint32_t object = sonic_arm9_word(task + 0x10u);
        if (object < 0x02000000u || object > 0x023ffe00u ||
            (animator != object + 0x94u && animator != object + 0xdcu) ||
            sonic_arm9_word(object + 0x68u) != 0x02322f68u ||
            sonic_arm9_word(object + 0x8cu) != 0x0236a6f0u) return x;
        // The laser tiles share the wall callback but use a different asset group.
        // The upright scenery slides out to the left during the glider
        // section. Steering left can otherwise pull it into the playfield.
        const int extra = (kSonicAspectWidths[g_sonic_active_aspect_mode] - 256) / 2;
        return static_cast<uint32_t>(std::min(static_cast<int32_t>(x), -extra * 4096));
    }

    static uint32_t altitude_enemy_activation_x(uint32_t original, uint32_t object) {
        if (render_width_ <= 256 || bus_debug_read8(9, 0x022c457cu) != 5u ||
            stage_event_type(sonic_arm9_word(object + 0x1e0u)) != 0xb8u)
            return original;
        const uint32_t player = sonic_arm9_word(0x0236ac60u);
        if (player < 0x02000000u || player > 0x023fff80u ||
            sonic_arm9_word(player + 0x68u) != 0x0234ec78u) return original;

        // The aircraft approaches while hidden and becomes visible 32 world
        // pixels before the supplied boundary. Use the middle of the wide
        // viewport as that reveal point and leave its native motion intact.
        const auto center = static_cast<int32_t>(sonic_arm9_word(camera + 4u)) +
            static_cast<int16_t>(halfword(camera + 0x18u)) * 256 +
            halfword(camera + 0x1eu) * 128;
        return static_cast<uint32_t>(center - 32 * 256);
    }

    static int32_t launcher_camera_x(int32_t camera_center, int32_t player_x, int32_t player_y) {
        if (render_width_ <= 256 || bus_debug_read8(9, 0x022c457cu) != 3u)
            return camera_center;
        constexpr int32_t radius = 64 * 256;
        constexpr int32_t full_weight_radius = 32 * 256;
        constexpr uint32_t pool = 0x022b49a8u;
        int32_t closest = radius;
        int32_t anchor = camera_center;
        for (uint32_t task = pool; task < pool + 256u * 0x1cu; task += 0x1cu) {
            if (sonic_arm9_word(task + 0x18u) != 0x200f6u ||
                !valid_task(task, 0x0206c3d0u, 0x022fb9c8u)) continue;
            const uint32_t object = sonic_arm9_word(task + 0x10u);
            if (object < 0x02000000u || object > 0x023ffe00u ||
                stage_event_type(sonic_arm9_word(object + 0x1e0u)) != 0xbbu) continue;
            const auto x = static_cast<int32_t>(sonic_arm9_word(object + 0x10u));
            const auto y = static_cast<int32_t>(sonic_arm9_word(object + 0x14u));
            const int32_t distance = std::max(std::abs(player_x - x), std::abs(player_y - y));
            if (distance >= closest) continue;
            closest = distance;
            anchor = x;
        }
        const int32_t weight = std::min(radius - closest, radius - full_weight_radius);
        return camera_center + static_cast<int32_t>(
            int64_t{anchor - camera_center} * weight / (radius - full_weight_radius));
    }

    static int32_t altitude_flight_x(int32_t x) {
        // The left lane alongside the tower is beyond the glider's steering
        // range. Bring its objects toward the flight path, retaining order
        // within the lane. Leave the outer cloud backdrop and wall in place.
        constexpr int32_t left = 13440 * 256, right = 13664 * 256;
        constexpr int32_t flight_left = 13740 * 256, flight_span = 48 * 256;
        if (x < left || x >= right) return x;
        return flight_left + static_cast<int32_t>(int64_t{x - left} * flight_span / (right - left));
    }

    static void adjust_altitude_flight_rings(uint32_t player) {
        if (render_width_ <= 256 || bus_debug_read8(9, 0x022c457cu) != 5u ||
            sonic_arm9_word(player + 0x68u) != 0x0234ec78u ||
            sonic_arm9_word(player + 0x10u) < 13664u * 256u) return;
        constexpr uint32_t pool = 0x022b49a8u;
        for (uint32_t task = pool; task < pool + 256u * 0x1cu; task += 0x1cu) {
            const uint32_t object = sonic_arm9_word(task + 0x10u);
            if (object < 0x02000000u || object > 0x023ff600u || (object & 3u)) continue;
            // Moving obstacles start out hidden and must cross the guest's
            // activation boundary under their own velocity. Repositioning
            // them while dormant could keep them hidden for the whole flight.
            if (valid_task(task, 0x0235bd10u, 0x0235c168u)) {
                // The ring task uses the same coordinates for its collectible
                // and its draw. Entries with no map record are dropped rings.
                for (uint32_t ring = object + 0x1a0u; ring < object + 0x9d4u; ring += 0x1cu) {
                    if (!halfword(ring + 0x10u) || !sonic_arm9_word(ring + 0x18u)) continue;
                    const auto x = static_cast<int32_t>(sonic_arm9_word(ring));
                    write(ring, altitude_flight_x(x));
                }
            }
        }
    }

    static void correct_rotated_stage_sprite_affine(uint32_t base, uint32_t animator) {
        // This hook runs inside the sprite cell loop. The stack local at
        // +0x14 is its entry index, and the placement matrices start at +0x50.
        if (render_width_ <= 256) return;
        const auto stage = bus_debug_read8(9, 0x022c457cu);
        if ((stage != 3u && stage != 4u) || sonic_arm9_word(base - 0x50u + 0x14u) != 0)
            return;
        const uint32_t task = sonic_arm9_word(0x022b4574u);
        const uint32_t destroy = stage == 3u ? 0x023184e4u : 0x0231af54u;
        if (!valid_task(task, 0x0206c3d0u, destroy)) return;
        const uint32_t object = sonic_arm9_word(task + 0x10u);
        if (object < 0x02000000u || object > 0x023fff24u || (object & 3u) ||
            (animator != object + 0x94u && animator != object + 0xdcu)) return;

        // The orb and the steam outlet apply camera scaling before rotation.
        // Move the scale factors to the screen axes for the cell placement and
        // its inverse texture matrix. The pipe can have different X/Y zoom.
        const int horizontal = stage == 3u ? render_width_ : applied_scales_[0];
        const int vertical = stage == 3u ? 256 : applied_scales_[1];
        if (!horizontal || !vertical) return;
        const auto scale = [](uint32_t address, int numerator, int denominator) {
            const int32_t old = static_cast<int32_t>(sonic_arm9_word(address));
            write(address, static_cast<uint32_t>(int64_t{old} * numerator / denominator));
        };
        for (uint32_t offset = 0; offset < 0x40u; offset += 0x10u) {
            const uint32_t position = base + offset;
            const uint32_t inverse = position + 0x40u;
            scale(position + 4u, horizontal, vertical);
            scale(position + 8u, vertical, horizontal);
            scale(inverse + 4u, vertical, horizontal);
            scale(inverse + 8u, horizontal, vertical);
        }
    }

    static uint32_t piston_tile_position_matrix(uint32_t base, unsigned tile_flip, uint32_t animator) {
        if (!wider_view_ || !independent_stage_view()) return base;
        correct_rotated_stage_sprite_affine(base, animator);
        const uint32_t piston = current_piston();
        if (!piston || (animator != piston + 0x20cu && animator != piston + 0x254u))
            return base;

        // An affine tile's placement follows the whole shaft. Its texture
        // still uses the tile's own flip. The two shaft tiles are mirrored
        // copies and otherwise collapse onto the same position when scaled.
        const unsigned shaft_flip = (sonic_arm9_word(animator + 0x2cu) >> 7) & 3u;
        return base + 16u * shaft_flip - 16u * tile_flip;
    }

    bool active() const { return task_ != 0; }
    bool centered() const { return center_enabled_; }
    int fov_percent() const { return fov_percent_; }

    void normalize_special_stage_return() {
        constexpr uint32_t game = 0x022c4560u;
        constexpr uint32_t special_stage = 0x40u;
        constexpr uint32_t portal_x = 12608u, landing_y = 2482u;
        const uint32_t stage = sonic_arm9_word(game + 0x18u);
        const bool leaf_storm = halfword(game + 0x1cu) == 0u;
        if (stage & special_stage) {
            pending_leaf_storm_return_ = leaf_storm &&
                sonic_arm9_word(game + 0x60u) == portal_x;
            return;
        }
        if (!pending_leaf_storm_return_ || !(stage & 1u)) return;
        if (!leaf_storm) {
            pending_leaf_storm_return_ = false;
            return;
        }
        const uint32_t player = sonic_arm9_word(0x0236ac60u);
        if (player < 0x02000000u || player > 0x023fff90u || (player & 3u) ||
            sonic_arm9_word(player + 0x68u) != 0x0234a288u) return;
        pending_leaf_storm_return_ = false;
        if (sonic_arm9_word(player + 0x10u) != portal_x * 256u) return;

        // The return recreates the player at an airborne checkpoint.
        // Place the fresh player on the landing below the portal before
        // the next physics tick can carry them into the hanging spring.
        write(player + 0x14u, landing_y * 256u);
        write(player + 0x20u, landing_y * 256u);
        bus_device_write16(9, player + 0x30u, 0u);
    }

    void clear_special_stage_return() { pending_leaf_storm_return_ = false; }

    // Runs after native tracking and before the camera's stage-specific offsets.
    static void center_view() {
        render_origin_valid_ = false;
        const bool launcher_view = render_width_ > 256 && bus_debug_read8(9, 0x022c457cu) == 3u;
        if (!independent_stage_view()) return;
        const uint32_t player = sonic_arm9_word(0x0236ac60u);
        if (player < 0x02000000u || player > 0x023fffe8u || (player & 3u)) return;
        adjust_altitude_flight_rings(player);
        if (!center_enabled_ && !launcher_view) return;

        for (unsigned axis = 0; axis < 2; ++axis) {
            if (axis && !center_enabled_) break;
            const uint32_t offset = 4u * axis;
            const auto player_position = static_cast<int32_t>(sonic_arm9_word(player + 0x10u + offset));
            const int32_t low = static_cast<int32_t>(sonic_arm9_word(camera + 0x4cu + offset));
            const int32_t high = static_cast<int32_t>(sonic_arm9_word(camera + 0x54u + offset));
            const int32_t scale = halfword(camera + 0x1eu + 2u * axis);
            const int32_t extent = scale * lcd_extent[axis];
            const auto current = static_cast<int32_t>(sonic_arm9_word(camera + 4u + offset));
            int32_t target = center_enabled_ ? player_position : current + extent / 2;
            if (!axis && launcher_view)
                target = launcher_camera_x(target, player_position,
                    static_cast<int32_t>(sonic_arm9_word(player + 0x14u)));
            if (!center_enabled_ && target == current + extent / 2) continue;
            const auto origin = std::clamp<int64_t>(
                int64_t{target} - extent / 2, low, std::max<int64_t>(low, int64_t{high} - extent));
            write(camera + 4u + offset, static_cast<uint32_t>(origin));
            write(secondary + 4u + offset, static_cast<uint32_t>(origin));
        }
    }

    static void begin_native_camera() {
        if (center_enabled_ || !wider_view_ || native_camera_phase_ || !independent_stage_view())
            return;
        // Native tracking and attached-object camera scripts retain their
        // original scale and lead. The wider viewport is applied for drawing.
        for (size_t i = 0; i < origin_fields.size(); ++i) {
            if (render_origin_valid_ && sonic_arm9_word(origin_fields[i]) == render_origins_[i])
                write(origin_fields[i], native_origins_[i]);
            write_scale(i, native_scales_[i]);
        }
        native_camera_phase_ = true;
    }

    static void latch_render_origin() {
        // The camera has applied its stage-specific offsets. Tile streaming
        // and the player model will both use these origins for this frame.
        if ((!center_enabled_ && !wider_view_) || !independent_stage_view()) return;
        const uint32_t player = sonic_arm9_word(0x0236ac60u);
        const bool valid_player = player >= 0x02000000u && player <= 0x023fffe8u && !(player & 3u);
        if (native_camera_phase_ && render_width_ > 256) {
            const auto previous_scales = native_scales_;
            for (size_t i = 0; i < scale_fields.size(); ++i)
                native_scales_[i] = halfword(scale_fields[i]);
            if (native_scales_ != previous_scales) {
                update_render_scales(fov_percent_, render_width_);
                refresh_object_loader(true, true);
            }
        }
        for (size_t i = 0; i < origin_fields.size(); ++i) {
            native_origins_[i] = sonic_arm9_word(origin_fields[i]);
            render_origins_[i] = native_origins_[i];
            if (!native_camera_phase_) continue;
            const unsigned axis = i % 2;
            const uint32_t base = i < 2 ? camera : secondary;
            const uint32_t offset = 4u * axis;
            const int64_t origin = static_cast<int32_t>(native_origins_[i]);
            const int64_t extent = int64_t{applied_scales_[i]} * lcd_extent[axis];
            const int64_t native_extent = int64_t{native_scales_[i]} * lcd_extent[axis];
            int64_t anchor = valid_player
                ? static_cast<int32_t>(sonic_arm9_word(player + 0x10u + offset)) - origin
                : native_extent / 2;
            // Extend the native horizontal camera symmetrically. Using
            // the player's changing lead as the widescreen anchor amplifies
            // every change between running, looking around and boosting.
            if (axis == 0 && render_width_ > 256) anchor = native_extent / 2;
            anchor = std::clamp<int64_t>(anchor, 0, native_extent);
            const int64_t extra = native_extent ? anchor * (extent - native_extent) / native_extent : 0;
            const int64_t low = static_cast<int32_t>(sonic_arm9_word(base + 0x4cu + offset));
            const int64_t high = static_cast<int32_t>(sonic_arm9_word(base + 0x54u + offset));
            render_origins_[i] = static_cast<uint32_t>(
                std::clamp(origin - extra, low, std::max(low, high - extent)));
            write(origin_fields[i], render_origins_[i]);
            write_scale(i, applied_scales_[i]);
        }
        native_camera_phase_ = false;
        render_origin_valid_ = true;
        const uint32_t scroll = sonic_arm9_word(camera + 0x18u);
        const auto world_position = [](uint32_t origin, uint16_t offset) {
            return static_cast<int32_t>(origin) + static_cast<int16_t>(offset) * 256;
        };
        nds_gpu2d_latch_sonic_stage_origin(world_position(render_origins_[0], scroll),
                                         world_position(render_origins_[1], scroll >> 16),
                                         halfword(scale_fields[0]), halfword(scale_fields[1]));
    }

    static void restore_render_origin() {
        if (!render_origin_valid_ || !independent_stage_view()) return;
        // The player task can change the camera while attached to a stage
        // object. Keep that routine's flags and state, and use the latched
        // origin for the stage objects and effects that draw after the player.
        for (size_t i = 0; i < origin_fields.size(); ++i) {
            if (native_camera_phase_) {
                native_origins_[i] = sonic_arm9_word(origin_fields[i]);
                write_scale(i, applied_scales_[i]);
            }
            write(origin_fields[i], render_origins_[i]);
        }
        native_camera_phase_ = false;
    }

    static uint32_t room_camera_value(uint32_t base, unsigned field, uint32_t value) {
        if (!wider_view_ || !render_origin_valid_ || native_camera_phase_ ||
            !independent_stage_view() || (base != camera && base != secondary))
            return value;
        const unsigned axis = field == 8u || field == 0x20u ? 1u : 0u;
        const size_t index = (base == camera ? 0u : 2u) + axis;
        if (field == 0x1eu || field == 0x20u) return native_scales_[index];
        if (!center_enabled_) return native_origins_[index];

        // Center the authored viewport within the same room bounds used by
        // the centered host view. Only the room's camera checks read this.
        const uint32_t player = sonic_arm9_word(0x0236ac60u);
        if (player < 0x02000000u || player > 0x023fffe8u || (player & 3u))
            return native_origins_[index];
        const int64_t target = static_cast<int32_t>(sonic_arm9_word(player + 0x10u + 4u * axis));
        const int64_t low = static_cast<int32_t>(sonic_arm9_word(base + 0x4cu + 4u * axis));
        const int64_t high = static_cast<int32_t>(sonic_arm9_word(base + 0x54u + 4u * axis));
        const int64_t extent = int64_t{native_scales_[index]} * lcd_extent[axis];
        return static_cast<uint32_t>(std::clamp(target - extent / 2, low, std::max(low, high - extent)));
    }

    void restore() {
        if (!active()) return;
        if (sonic_arm9_word(task_slot) == task_ &&
            valid_task(task_, 0x02339dd4u, 0x02339eecu) &&
            sonic_arm9_word(task_ + 16u) == work_) {
            begin_native_camera();
            apply_fov(100);
            write(flags, (sonic_arm9_word(flags) & ~mode_bits) | saved_mode_);
            write(previous_flags, (sonic_arm9_word(previous_flags) & ~mode_bits) | saved_mode_);
            write(camera + 0xd4u, saved_separation_x_);
            write(camera + 0xd8u, saved_separation_y_);
            write(secondary + 0x38u,
                  (sonic_arm9_word(secondary + 0x38u) & ~target_byte) | secondary_target_);
            write(secondary + 0x3cu, secondary_anchor_x_);
            write(secondary + 0x40u, secondary_anchor_y_);
            // Put the partner camera back alongside the current main view.
            write(secondary + 4u, sonic_arm9_word(camera + 4u) + saved_separation_x_);
            write(secondary + 8u, sonic_arm9_word(camera + 8u) + saved_separation_y_);
            write(secondary + 12u, sonic_arm9_word(camera + 12u) + saved_separation_x_);
            write(secondary + 16u, sonic_arm9_word(camera + 16u) + saved_separation_y_);
            route(saved_lcd_);
            refresh_object_loader(false);
        }
        reset();
    }

    void update(bool enabled, bool center, int percent, uint16_t render_width) {
        if (!enabled) {
            restore();
            return;
        }
        const uint32_t task = sonic_arm9_word(task_slot);
        if (!valid_task(task, 0x02339dd4u, 0x02339eecu)) {
            reset();
            return;
        }
        const uint32_t work = sonic_arm9_word(task + 16u);
        if (active() && (task_ != task || work_ != work)) reset();
        const uint32_t stage = sonic_arm9_word(0x022c4578u);
        // The stage timer flag clears before results while the camera is still live.
        const bool stage_playing = (stage & 3u) != 0u || sonic_current_scene() == SonicScene::Gameplay;
        const bool altitude_ready = render_width > 256 && !(stage & 1u) &&
            bus_debug_read8(9, 0x022c457cu) == 5u &&
            sonic_current_scene() == SonicScene::StageReady;
        const bool normal_act = (stage & 0x70u) == 0u && stage_playing && !altitude_ready &&
            bus_debug_read8(9, 0x022c457cu) < 7 &&
            bus_debug_read8(9, 0x022c457du) < 2;
        if (!normal_act) {
            restore();
            return;
        }
        const uint32_t live_flags = sonic_arm9_word(flags);
        if (!active()) {
            const uint32_t player = sonic_arm9_word(0x0236ac60u);
            if ((live_flags & (linked | pending_switch)) != linked ||
                player < 0x02000000u || player >= 0x02400000u || (player & 3u) ||
                bus_debug_read8(9, camera + 0x3au) != 0)
                return;
            task_ = task;
            work_ = work;
            saved_mode_ = live_flags & mode_bits;
            secondary_target_ = sonic_arm9_word(secondary + 0x38u) & target_byte;
            secondary_anchor_x_ = sonic_arm9_word(secondary + 0x3cu);
            secondary_anchor_y_ = sonic_arm9_word(secondary + 0x40u);
            saved_separation_x_ = sonic_arm9_word(camera + 0xd4u);
            saved_separation_y_ = sonic_arm9_word(camera + 0xd8u);
            saved_lcd_ = nds_powercontrol9() & 0x8000u;
            write(secondary + 4u, sonic_arm9_word(camera + 4u));
            write(secondary + 8u, sonic_arm9_word(camera + 8u));
            write(secondary + 12u, sonic_arm9_word(camera + 12u));
            write(secondary + 16u, sonic_arm9_word(camera + 16u));
            std::fprintf(stderr, "[sonic-pc] Continuous camera active\n");
        }
        write(flags, (live_flags & ~mode_bits) | independent);
        write(camera + 0xd4u, 0u);
        write(camera + 0xd8u, 0u);
        // Both views use player 0, as in the game's independent configuration.
        write(secondary + 0x38u, sonic_arm9_word(secondary + 0x38u) & ~target_byte);
        if (center != center_enabled_ || percent != fov_percent_ || render_width != render_width_) {
            begin_native_camera();
            render_origin_valid_ = false;
            native_camera_phase_ = false;
            refresh_object_loader(true, true);
        }
        center_enabled_ = center;
        apply_fov(percent, render_width);
        write(secondary + 0x3cu, sonic_arm9_word(camera + 0x3cu));
        write(secondary + 0x40u, sonic_arm9_word(camera + 0x40u));
        route(0x8000u);
        refresh_object_loader(true);
    }
};

// The delta wing is a separate stage task from the flight rail. Older
// states can retain the rail and player action after the model task is gone.
class SonicGliderRecovery {
    static inline uint32_t pending_player_ = 0;
    static inline uint32_t pending_event_ = 0;
    static inline uint32_t last_player_ = 0;
    static inline uint64_t next_check_ = 0;

    static bool work_address(uint32_t p) {
        return p >= 0x02000000u && p <= 0x023ffa84u && !(p & 3u);
    }

    static void attach(uint32_t model, uint32_t player) {
        // Preserve the original event coordinates in the constructor's
        // respawn record. Move only the model work to its current rider.
        const uint32_t x = sonic_arm9_word(player + 0x10u);
        const uint32_t y = sonic_arm9_word(player + 0x14u) + 0xc00u;
        bus_device_write32(9, model + 0x10u, x);
        bus_device_write32(9, model + 0x14u, y);
        bus_device_write32(9, model + 0x1cu, x);
        bus_device_write32(9, model + 0x20u, y);
        bus_device_write32(9, model + 0x204u, player);
        bus_device_write32(9, model + 0x54u, sonic_arm9_word(model + 0x54u) | 2u);
        bus_device_write16(9, model + 0x5cu,
                           static_cast<uint16_t>(sonic_arm9_word(model + 0x5cu) & ~0x200u));
    }

public:
    static void reset() {
        pending_player_ = pending_event_ = last_player_ = 0;
        next_check_ = 0;
    }

    static int args(uint32_t* regs) {
        const uint32_t player = regs[0];
        if (!work_address(player) || player != sonic_arm9_word(0x0236ac60u) ||
            (sonic_arm9_word(0x022c457cu) & 0xffffu) != 5u ||
            sonic_arm9_word(player + 0x68u) != 0x0234ec78u ||
            sonic_arm9_word(0x0230ca50u) != 0xe92d4ff0u)
            return 0;
        const uint64_t tick = scheduler_system_timestamp();
        if (last_player_ == player && tick < next_check_) return 0;
        last_player_ = player;
        next_check_ = tick + 16u * kSystemCyclesPerFrame;

        const uint32_t rail = sonic_arm9_word(player + 0x3e8u);
        if (!work_address(rail)) return 0;
        const uint32_t rail_event = sonic_arm9_word(rail + 0x1e0u);
        if (rail_event < 0x0200005cu || rail_event > 0x023ffffcu ||
            (sonic_arm9_word(rail_event) >> 16) != 0xb6u) return 0;
        // In USA Altitude Limit Act 1 the rail's authored delta-wing
        // pickup is the B5 record 92 bytes before the B6 rail record.
        const uint32_t event = rail_event - 0x5cu;
        if ((sonic_arm9_word(event) >> 16) != 0xb5u) return 0;

        std::array<uint32_t, 256 * 7> tasks{};
        bus_debug_copy(9, 0x022b49a8u, reinterpret_cast<uint8_t*>(tasks.data()), sizeof(tasks));
        for (size_t i = 0; i < tasks.size(); i += 7) {
            const uint32_t work = tasks[i + 4];
            if (tasks[i + 2] != 0x0206c3d0u || tasks[i + 3] != 0x022fb9c8u ||
                (tasks[i + 5] & 1u) || tasks[i + 6] != 0x20800u || !work_address(work) ||
                sonic_arm9_word(work + 0x1e0u) != event ||
                sonic_arm9_word(work + 0x68u) != 0x0230c89cu ||
                (sonic_arm9_word(work + 0x54u) & 4u))
                continue;
            if (!sonic_arm9_word(work + 0x204u)) attach(work, player);
            return 0;
        }
        pending_player_ = player;
        pending_event_ = event;
        regs[0] = event;
        regs[1] = 11448u * 256u;
        regs[2] = 560u * 256u;
        return 1;
    }

    static void finish(uint32_t model) {
        if (pending_player_ && work_address(model) &&
            sonic_arm9_word(model + 0x1e0u) == pending_event_ &&
            sonic_arm9_word(model + 0x68u) == 0x0230c89cu)
            attach(model, pending_player_);
        pending_player_ = pending_event_ = 0;
    }
};

constexpr SDL_FPoint kSonicHiddenEffect{-1, -1};

static bool sonic_stage_work_address(uint32_t address, uint32_t size) {
    return address >= 0x02000000u && address <= 0x02400000u - size && !(address & 3u);
}

static int32_t sonic_stage_position(uint32_t address, unsigned offset) {
    return static_cast<int32_t>(sonic_arm9_word(address + offset));
}

struct SonicEffectCamera {
    int raster_width, visible_width;
    static constexpr uint32_t camera = 0x0236aad8u;
    int scale_x = sonic_arm9_word(camera + 0x1cu) >> 16;
    int scale_y = sonic_arm9_word(camera + 0x20u) & 0xffff;
    uint32_t scroll = sonic_arm9_word(camera + 0x18u);
    int32_t origin_x = sonic_stage_position(camera, 4);
    int32_t origin_y = sonic_stage_position(camera, 8);

    SDL_FPoint project(int64_t x, int64_t y) const {
        if (!scale_x || !scale_y) return kSonicHiddenEffect;
        const float sx = float(x - origin_x - static_cast<int16_t>(scroll) * 256) *
            raster_width / (256.0f * scale_x) - (raster_width - visible_width) / 2.0f;
        const float sy = float(y - origin_y - static_cast<int16_t>(scroll >> 16) * 256) / scale_y;
        return {sx / visible_width, sy / 192.0f};
    }
};

// Match the airborne R-button path and its lock-on branch in the USA
// player overlay. The target is the one selected by the guest collision pass.
static SDL_FPoint sonic_homing_reticle(const SonicEffectCamera& view, uint32_t player) {
    constexpr SDL_FPoint hidden = kSonicHiddenEffect;
    if (!sonic_stage_work_address(player, 0x424) || sonic_arm9_word(player + 0x68u) != 0x0234a288u ||
        sonic_arm9_word(player + 0x344u) != 0x02348ca8u ||
        (sonic_arm9_word(player + 0x58u) & 1u) || (sonic_arm9_word(player + 0x32cu) & 2u))
        return hidden;
    const unsigned animation = sonic_arm9_word(player + 0x328u) & 0xffffu;
    if (animation >= 0x18 && animation != 0x30) return hidden;
    const uint32_t target = sonic_arm9_word(player + 0x3dcu);
    if (!sonic_stage_work_address(target, 0x150) || (sonic_arm9_word(target + 0x54u) & 4u))
        return hidden;
    int64_t x = sonic_stage_position(target, 0x10);
    int64_t y = sonic_stage_position(target, 0x14);
    const int64_t dx = (x - sonic_stage_position(player, 0x10)) >> 8;
    const int64_t dy = (y - sonic_stage_position(player, 0x14)) >> 8;
    if (dx * dx + dy * dy >= 0x8000)
        return hidden;
    constexpr double angle_units_per_radian = 65536.0 / 6.283185307179586;
    const auto angle = static_cast<uint16_t>(
        std::lround(std::atan2(double(dy), double(dx)) * angle_units_per_radian) +
        (bus_debug_read8(9, player + 5u) << 8));
    if (angle >= 0x8000u) return hidden;

    // ObjRect's first hurtbox is stored in world pixels relative to the
    // object's origin. Keep the original origin for attack eligibility.
    if (sonic_arm9_word(target + 0x14cu) == target) {
        const uint32_t start = sonic_arm9_word(target + 0x140u);
        const uint32_t end = sonic_arm9_word(target + 0x144u);
        const int left = static_cast<int16_t>(start), top = static_cast<int16_t>(start >> 16);
        const int right = static_cast<int16_t>(end), bottom = static_cast<int16_t>(end >> 16);
        if (right > left && bottom > top && right - left <= 256 && bottom - top <= 256) {
            x += (left + right) * 128;
            y += (top + bottom) * 128;
        }
    }
    const auto point = view.project(x, y);
    return point.x >= 0 && point.x < 1 && point.y >= 0 && point.y < 1 ? point : hidden;
}

struct SonicBoostSpark {
    SDL_FPoint position = kSonicHiddenEffect;
    float size = 0;
    uint8_t frame = 0, opacity = 0;
};

class SonicBoostTrail {
    static constexpr uint64_t lifetime = 15;
    static constexpr int aura_rear = 32 * 256;
    static constexpr std::array<int, 9> wake_offsets{-16, 4, 17, -6, 11, -13, 1, 15, -9};
    static inline uint32_t ribbon_ = 0;
    struct Spark {
        int64_t x = 0, y = 0;
        uint64_t born = 0;
        uint8_t frame = 0;
    };
    std::array<Spark, 16> trail_{};
    uint64_t last_tick_ = 0;
    uint32_t player_ = 0;
    size_t next_ = 0;
    int32_t last_x_ = 0, last_y_ = 0;

public:
    using Frame = std::array<SonicBoostSpark, 16>;

    static void note_native_ribbon() {
        const uint32_t task = sonic_arm9_word(0x022b4574u);
        ribbon_ = sonic_stage_work_address(task, 0x14) ? sonic_arm9_word(task + 0x10u) : 0u;
    }

    void clear() {
        player_ = 0;
        trail_ = {};
        next_ = 0;
        ribbon_ = 0;
    }

private:
    static bool sample_native_ribbon(const SonicEffectCamera& camera, uint32_t player,
                                     uint64_t tick, Frame& output) {
        if (camera.scale_x <= 0 || camera.scale_y <= 0 ||
            !sonic_stage_work_address(ribbon_, 0x2a4) ||
            sonic_arm9_word(ribbon_ + 0x70u) != 0x02326744u ||
            sonic_arm9_word(ribbon_ + 0x134u) != player) return false;

        // The guest keeps eleven cross-sections, newest first. Sample at
        // fixed distances along their midpoints so the wake follows slopes.
        const uint32_t count = sonic_arm9_word(ribbon_ + 0x2a0u);
        if (count < 1 || count > 10) return false;
        uint32_t node = sonic_arm9_word(ribbon_ + 0x29cu);
        SDL_FPoint previous{};
        float distance = 0.0f;
        float next = aura_rear;
        size_t spark = 0;
        for (uint32_t i = 0; i <= count && spark < output.size(); ++i) {
            const uint32_t offset = node - ribbon_;
            if (offset < 0x13cu || offset > 0x27cu || (offset - 0x13cu) % 32u)
                return false;
            const SDL_FPoint middle{
                sonic_stage_position(node, 0) * 0.5f + sonic_stage_position(node, 12) * 0.5f,
                sonic_stage_position(node, 4) * 0.5f + sonic_stage_position(node, 16) * 0.5f,
            };
            const float dx = middle.x - previous.x, dy = middle.y - previous.y;
            const float length = i ? std::hypot(dx, dy) : 0.0f;
            while (length > 0.0f && next <= distance + length && spark < output.size()) {
                const float fraction = (next - distance) / length;
                // Spread the sparks across the wake using the local ribbon normal.
                const float sideways = wake_offsets[spark % wake_offsets.size()] * 256.0f / length;
                const float x = previous.x + dx * fraction - dy * sideways;
                const float y = previous.y + dy * fraction + dx * sideways;
                const float max_size = std::clamp(13.0f * 256.0f / camera.scale_y, 9.0f, 13.0f);
                const float size = max_size - std::min(5.0f, spark * 0.45f);
                output[spark] = {camera.project(static_cast<int64_t>(x), static_cast<int64_t>(y)),
                                 size, static_cast<uint8_t>((spark + tick / 3) & 1u),
                                 static_cast<uint8_t>(255u - 9u * spark)};
                ++spark;
                next += 10.0f * 256.0f;
            }
            distance += length;
            previous = middle;
            node = sonic_arm9_word(node + 0x1cu);
        }
        return spark != 0;
    }

public:
    Frame sample(const SonicEffectCamera& camera, uint32_t player, uint64_t tick) {
        Frame output{};
        // Native player moveFlag carries this bit only during the boost.
        if (!sonic_stage_work_address(player, 0x5e) ||
            !(sonic_arm9_word(player + 0x58u) & 0x02000000u)) {
            clear();
            return output;
        }
        Frame native{};
        if (sample_native_ribbon(camera, player, tick, native)) return native;

        const int32_t x = sonic_stage_position(player, 0x10);
        const int32_t y = sonic_stage_position(player, 0x14);
        if (player_ != player || std::abs(int64_t{x} - last_x_) > 96 * 256 ||
            std::abs(int64_t{y} - last_y_) > 96 * 256 || tick < last_tick_) {
            clear();
            player_ = player;
            last_tick_ = tick ? tick - 1 : 0;
        }

        if (tick != last_tick_) {
            const int direction = sonic_arm9_word(player + 0x5cu) & 1u ? -1 : 1;
            // A boost can start before the ribbon has any usable length.
            // Use the same height spread around the player's center.
            const size_t phase = (tick / 2) % wake_offsets.size();
            for (size_t i = 0; i < 2; ++i) {
                trail_[next_] = {int64_t{x} - direction * (aura_rear + int(i) * 7 * 256),
                                 int64_t{y} + wake_offsets[(phase + i * 3) % wake_offsets.size()] * 256,
                                 tick, static_cast<uint8_t>((phase + i) & 1u)};
                next_ = (next_ + 1) % trail_.size();
            }
            last_tick_ = tick;
            last_x_ = x;
            last_y_ = y;
        }

        for (size_t i = 0; i < trail_.size(); ++i) {
            const auto& spark = trail_[i];
            const uint64_t age = tick - spark.born;
            if (spark.born == 0 || age >= lifetime) continue;
            output[i] = {camera.project(spark.x, spark.y),
                         12.0f - float(age) * 0.36f, spark.frame,
                         static_cast<uint8_t>(235u - age * 13u)};
        }
        return output;
    }
};

struct SonicFrameView {
    int focus;
    bool player;
    bool stack_screens;
    bool horizontal_screens;
    bool boss_hud;
    bool pan_gameplay;
    bool boss_panel;
    int panel_lcd = -1;
    bool rings_panel = false;
    bool map_stats = false;
    bool menu_art = false;
    bool character_art = false;
    bool title_prompt = false;
    bool opening_art = false;
    bool stage_ready_art = false;
    bool altitude_ready_art = false;
    bool special_intro_art = false;
    bool special_stage_play = false;
    bool special_stage_tap = false;
    bool native_options = false;
    bool title_backdrop = false;
    int effects_lcd = -1;
    SDL_FPoint homing_reticle = kSonicHiddenEffect;
    const SonicBoostTrail::Frame* boost_sparks = nullptr;
    bool blaze_boost = false;


    uint8_t foreground_layers() const {
        // OBJ plus BG1 for the Special Stage's scrolling instructions.
        return special_intro_art ? 0x12u : menu_art ? 0x10u : 0u;
    }

    unsigned visible_lcds() const {
        return focus < 0 || boss_hud ? 3u : 1u << focus;
    }
};

struct SonicLcdPrediction {
    int expected_lcd = -1;
    int tried_from = -1;
};
SonicLcdPrediction g_sonic_lcd_prediction;

void sonic_reset_lcd_prediction() {
    g_sonic_lcd_prediction = {};
}

void sonic_predict_lcd(SonicFrameView& view, int published_lcd) {
    auto& prediction = g_sonic_lcd_prediction;
    if (prediction.expected_lcd >= 0) {
        if (published_lcd == prediction.expected_lcd) {
            std::fprintf(stderr, "[sonic-pc] Predicted LCD %d confirmed by next frame\n",
                         published_lcd);
        } else {
            std::fprintf(stderr, "[sonic-pc] Prediction did not confirm; restored LCD %d\n",
                         published_lcd);
        }
        prediction.expected_lcd = -1;
    }
    if (prediction.tried_from == published_lcd) return;
    prediction.tried_from = -1;

    // The verified USA overlay's callback consumes the pending bit and then
    // writes the target to POWCNT1. Check the code and literal before using
    // its title-specific RAM layout.
    int target = nds_powercontrol9() & 0x8000u ? 0 : 1;
    const char* signal = "display control";
    if (sonic_arm9_word(0x02338730u) == 0xe2110c02u &&
        sonic_arm9_word(0x02338738u) == 0xe2110b01u &&
        sonic_arm9_word(0x02338770u) == 0x0236aad8u) {
        const uint32_t flags = sonic_arm9_word(0x0236aba0u);
        if (flags & 0x200u) {
            target = flags & 0x400u ? 0 : 1;
            signal = "pending flag";
        }
    }
    if (target == published_lcd) return;

    // Give the next LCD at most one frame of lead. If the prediction fails,
    // wait for an actual route change before attempting another.
    prediction.tried_from = published_lcd;
    prediction.expected_lcd = target;
    view.focus = target;
    std::fprintf(stderr, "[sonic-pc] Predicting LCD %d -> %d via %s\n",
                 published_lcd, target, signal);
}

SonicFrameView sonic_frame_view(bool separate, bool menu_open, int main_lcd,
                               uint64_t now_ns, SonicScene& scene, uint32_t& scene_work,
                               bool& stage_paused) {
    scene_work = 0;
    scene = sonic_current_scene(&scene_work, &stage_paused);
    // Both publisher logos are live on opposite LCDs during the native
    // splash task. Give the first one 2.5 seconds before switching LCDs.
    static bool was_splash = false;
    static uint64_t splash_start_ns = 0;
    if (scene == SonicScene::PublisherSplash && !was_splash)
        splash_start_ns = now_ns;
    was_splash = scene == SonicScene::PublisherSplash;
    const bool map_stats = scene == SonicScene::ZoneMap;
    const bool menu_art = scene == SonicScene::MainMenu || scene == SonicScene::CharacterSelect;
    const bool zone_dialog = scene == SonicScene::ZoneDialog;
    const bool selected = map_stats || menu_art || zone_dialog ||
        scene == SonicScene::ZoneActSelect || scene == SonicScene::Selection;
    const bool single_screen = !separate && g_sonic_pc.screen_mode;
    // A blanked engine has no published LCD, but POWCNT1 still routes it.
    // Keep focused scenes on that canvas throughout the display-mode switch.
    if (single_screen && main_lcd < 0)
        main_lcd = (nds_powercontrol9() & 0x8000u) ? 0 : 1;
    const bool compose_menu = single_screen && menu_art;
    const bool show_map_stats = single_screen && map_stats;
    const bool map_menu = zone_dialog || scene == SonicScene::ZonePause ||
        scene == SonicScene::ZoneActSelect;
    static uint64_t last_map_ns = 0;
    if (map_stats || map_menu) last_map_ns = now_ns;
    const bool map_exit = scene == SonicScene::Other && last_map_ns &&
        now_ns - last_map_ns < 1'000'000'000ull;
    static uint64_t last_title_ns = 0;
    if (scene == SonicScene::TitleScreen) last_title_ns = now_ns;
    const bool title_exit = scene == SonicScene::Other && last_title_ns &&
        now_ns - last_title_ns < 1'000'000'000ull;
    const bool boot = title_exit || scene == SonicScene::PublisherSplash ||
        scene == SonicScene::OpeningAnimation || scene == SonicScene::TitleScreen;
    if (single_screen && boot) {
        constexpr uint64_t splash_logo_ns = 2'500'000'000ull;
        const int lcd = scene == SonicScene::OpeningAnimation ||
            (was_splash && now_ns - splash_start_ns >= splash_logo_ns) ? 1 : 0;
        SonicFrameView view{};
        view.focus = lcd;
        view.opening_art = scene == SonicScene::OpeningAnimation;
        view.menu_art = view.opening_art;
        view.title_prompt = scene == SonicScene::TitleScreen;
        view.title_backdrop = view.title_prompt || title_exit;
        return view;
    }
    static uint64_t last_boss_intro_ns = 0;
    static int last_boss_intro_lcd = 1;
    const bool boss_intro = scene == SonicScene::BossTransition || scene == SonicScene::BossEntry;
    const bool boss_loading = scene == SonicScene::Other && last_boss_intro_ns &&
        now_ns - last_boss_intro_ns < 1'500'000'000ull;
    if (single_screen && (boss_intro || boss_loading || scene == SonicScene::StageReady)) {
        SonicFrameView view{};
        view.focus = boss_loading ? last_boss_intro_lcd : main_lcd;
        if (scene == SonicScene::BossTransition && scene_work <= 0x023ff424u) {
            // The cutscene renders the two cameras in alternate frames.
            // The model's signed height crosses zero as it reaches the upper LCD.
            std::array<uint8_t, 4> height{};
            bus_debug_copy(9, scene_work + 0xbd8u, height.data(), height.size());
            view.focus = ((height[3] & 0x80u) != 0 ||
                (height[0] | height[1] | height[2] | height[3]) == 0) ? 1 : 0;
        }
        if (boss_intro) {
            last_boss_intro_ns = now_ns;
            last_boss_intro_lcd = view.focus;
        }
        view.stage_ready_art = scene == SonicScene::BossEntry || scene == SonicScene::StageReady;
        view.altitude_ready_art = scene == SonicScene::StageReady &&
            bus_debug_read8(9, 0x022c457cu) == 5u;
        return view;
    }
    if (scene == SonicScene::Options) {
        SonicFrameView view{};
        view.focus = -1;
        view.native_options = true;
        view.horizontal_screens = true;
        return view;
    }
    static uint64_t last_special_scene_ns = 0;
    static int last_special_lcd = 1;
    const bool special_intro = scene == SonicScene::SpecialStageIntro;
    const bool special_play = scene == SonicScene::SpecialStagePlay &&
        !(bus_debug_read8(9, 0x022c4ef0u) & 1u);
    const bool special_emeralds = scene == SonicScene::SpecialStageEmeralds;
    if (special_intro || special_emeralds) {
        last_special_scene_ns = now_ns;
        // Engine B draws the wheel while Engine A draws the model.
        last_special_lcd = special_emeralds ? (main_lcd == 0 ? 1 : 0) : 1;
    } else if (scene != SonicScene::Other) {
        last_special_scene_ns = 0;
    }
    const bool special_loading = scene == SonicScene::Other && last_special_scene_ns &&
        now_ns - last_special_scene_ns < 1'500'000'000ull;
    if (single_screen && (special_intro || special_loading || special_play || special_emeralds)) {
        SonicFrameView view{};
        view.focus = special_play ? 1 : last_special_lcd;
        // After accepting touch, the DS draws the moving model through the
        // former prompt area. Use the full touch LCD for that animation.
        const bool show_prompt_layout = special_intro && scene_work >= 0x02000000u &&
            scene_work <= 0x023fffd0u && !(scene_work & 3u) &&
            static_cast<int32_t>(sonic_arm9_word(scene_work + 0x2cu)) <= 92;
        view.menu_art = show_prompt_layout;
        view.special_intro_art = show_prompt_layout;
        view.special_stage_play = special_play;
        return view;
    }
    if (compose_menu || show_map_stats || (single_screen && (map_menu || map_exit)))
        return {1, false, false, false, false, false, false,
                show_map_stats ? 0 : -1, false, show_map_stats, compose_menu,
                compose_menu && scene == SonicScene::CharacterSelect};
    const bool boss = scene == SonicScene::BossBattle;
    const bool player = boss || scene == SonicScene::BossVictory ||
        scene == SonicScene::Gameplay;
    const bool game_paused = (boss || scene == SonicScene::Gameplay) &&
        (bus_debug_read8(9, 0x022c4ef0u) & 1u) != 0;
    const bool force_dual = separate && (menu_open || game_paused);
    const bool boss_results = scene == SonicScene::Results &&
        bus_debug_read8(9, 0x022c457du) == 2;
    // Engine A draws the regular-act start prompt and results on its routed LCD.
    const int focus = single_screen ? main_lcd :
        sonic_pc_focus_screen(g_sonic_pc.screen_mode != 0, (player || boss_results) && !force_dual, main_lcd);
    return {
        focus,
        player,
        scene == SonicScene::BossTransition || (selected && !menu_open),
        false,
        separate && boss,
        scene == SonicScene::Gameplay && !game_paused,
        boss,
    };
}

#if defined(NDS_HAVE_SDL3)
#include "sonic_glove_cursor.inc"

std::array<SDL_DisplayID, 2> sonic_monitor_pair() {
    const SDL_DisplayID primary = SDL_GetPrimaryDisplay();
    int count = 0;
    SDL_DisplayID* displays = SDL_GetDisplays(&count);
    SDL_DisplayID secondary = 0;
    for (int i = 0; primary && i < count; ++i) {
        if (displays[i] != primary) {
            secondary = displays[i];
            break;
        }
    }
    SDL_free(displays);
    return {primary, secondary};
}

bool sonic_place_on_monitor(SDL_Window* window, SDL_DisplayID display) {
    const auto center = SDL_WINDOWPOS_CENTERED_DISPLAY(display);
    return SDL_SetWindowPosition(window, center, center) && SDL_SyncWindow(window) &&
           SDL_GetDisplayForWindow(window) == display;
}
#endif

bool sonic_create_presentation(NdsFrontendOptions& options, FrontendPresentation& p) {
#if defined(NDS_HAVE_SDL3)
    if (g_sonic_pc.dual_monitors) {
        const auto displays = sonic_monitor_pair();
        if (displays[1]) {
            auto separate_options = options;
            separate_options.screen_layout = NdsScreenLayout::Separate;
            // Both monitors can draw either native LCD as the active screen
            // changes. Fit-to-Screen scales those LCDs at presentation time.
            separate_options.adaptive_screens = 0;
            if (create_presentation(separate_options, p, false) &&
                sonic_place_on_monitor(p.windows[0], displays[0]) &&
                sonic_place_on_monitor(p.windows[1], displays[1])) {
                options = std::move(separate_options);
                p.monitor_lcds = sonic_monitor_lcds(g_sonic_pc.dual_monitors_inverted, -1);
                SDL_RaiseWindow(p.windows[0]);
                return true;
            }
            destroy_presentation(p);
            p = {};
        }
        std::fprintf(stderr, "[sonic-pc] Dual monitors unavailable; using one window\n");
    }
#endif
    options.screen_layout = NdsScreenLayout::Stacked;
    return create_presentation(options, p, false);
}

NdsFullscreenMode sonic_pc_fullscreen_mode(int window_mode, bool separate) {
    if (window_mode == 0) return NdsFullscreenMode::Off;
    // In the two-window layout both LCDs must stay visible as either window
    // gains focus. Keep each monitor at its desktop resolution and refresh.
    if (separate || window_mode == 2) return NdsFullscreenMode::Borderless;
    return NdsFullscreenMode::Exclusive;
}

bool sonic_apply_pc_video(FrontendPresentation& p, NdsFrontendOptions& options,
                          const SonicPcPreferences* previous = nullptr) {
    const auto mode = sonic_pc_fullscreen_mode(g_sonic_pc.window_mode, p.separate);
    const bool different_window = !previous ||
        sonic_pc_fullscreen_mode(previous->window_mode, p.separate) != mode;
    const bool different_size = !previous || previous->resolution != g_sonic_pc.resolution;
    const bool auto_orientation = previous &&
        (previous->screen_mode != g_sonic_pc.screen_mode ||
         previous->aspect_mode != g_sonic_pc.aspect_mode ||
         (!p.separate && !g_sonic_pc.screen_mode && !g_sonic_pc.resolution &&
          (previous->lcd_layout != g_sonic_pc.lcd_layout ||
           previous->lcd_gap != g_sonic_pc.lcd_gap)));
    const int window_count = p.separate ? 2 : 1;
    for (int screen = 0; screen < window_count; ++screen) {
        SDL_Window* window = p.windows[screen];
        if (different_window || (mode == NdsFullscreenMode::Exclusive && different_size)) {
            if (!set_window_fullscreen(window, mode)) return false;
        }
        if (mode == NdsFullscreenMode::Off && (different_window || different_size || auto_orientation)) {
            int width, height;
            sonic_pc_window_pixels(width, height, p.separate);
            if (p.separate && g_sonic_pc.resolution == 0) {
                width = p.screen_widths[screen] * kWindowScale;
                height = kScreenHeight * kWindowScale;
            }
#if defined(NDS_HAVE_SDL3)
            const SDL_DisplayID display = p.separate ? SDL_GetDisplayForWindow(window) : 0;
#endif
#if defined(NDS_HAVE_SDL3)
            const float aspect = !p.separate && g_sonic_pc.screen_mode && !g_sonic_pc.resolution
                ? static_cast<float>(width) / height : 0.0f;
            if (!SDL_SetWindowAspectRatio(window, aspect, aspect)) return false;
#endif
            if (!SDL_SetWindowBordered(window, true) ||
                !SDL_SetWindowSize(window, width, height)) return false;
#if defined(NDS_HAVE_SDL3)
            if (display && !sonic_place_on_monitor(window, display)) return false;
#endif
        }
    }
    if (g_sonic_pc.filter == 2) {
        for (int screen = 0; screen < 2; ++screen) {
            if (p.edge_textures[screen]) continue;
            p.edge_textures[screen] = SDL_CreateTexture(p.renderers[screen],
                SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                p.screen_widths[screen] * 2, kScreenHeight * 2);
            if (!p.edge_textures[screen] ||
                !SDL_SetTextureScaleMode(p.edge_textures[screen],SDL_SCALEMODE_LINEAR)) {
                if (p.edge_textures[screen]) SDL_DestroyTexture(p.edge_textures[screen]);
                p.edge_textures[screen] = nullptr;
                return false;
            }
        }
    }
    for (auto* texture : p.textures) {
        if (texture && !SDL_SetTextureScaleMode(texture,
                g_sonic_pc.filter == 1 ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST)) return false;
    }
    options.fullscreen=mode;
    // Changing a view never writes into the emulated console or moves Sonic.
    // Mouse coordinates are re-established in the newly presented viewport.
    nds_set_touch(0,0,false);
    return true;
}

bool sonic_apply_internal_resolution(int preset, int previous, FrontendPresentation& p) {
#if defined(NDS_HAVE_COMPUTE_RENDERER)
    auto height = [](int index) -> uint16_t {
        return index ? kSonicRasterHeights[index] : 0;
    };
    if (!preset && (nds_gpu3d_renderer_policy() != NdsGpu3dRendererPolicy::Compute ||
                    !nds_compute_host_active())) {
        nds_compute_host_stop();
        return nds_gpu3d_set_pc_raster_height(0);
    }
    if (!nds_gpu3d_set_pc_raster_height(height(preset))) return false;
    if (nds_compute_host_active()) {
        if (nds_compute_host_make_current() && nds_gpu3d_use_compute_renderer()) return true;
    } else {
        if (p.pc_gl_context)
            SDL_GL_MakeCurrent(p.windows[0], static_cast<SDL_GLContext>(p.pc_gl_context));
        if (nds_compute_host_start(nullptr, true, p.pc_gl_context) && nds_compute_host_active())
            return true;
    }
    nds_gpu3d_set_pc_raster_height(height(previous));
#else
    (void)previous;
    (void)p;
#endif
    return preset == 0;
}

bool sonic_upload_pc_raster(FrontendPresentation& p, int screen, int lcd,
                            const uint32_t* pixels, int width, unsigned foreground) {
    p.raster_ready[screen] = false;
#if defined(NDS_HAVE_COMPUTE_RENDERER)
    NdsGpu2dPcRasterFrame layers{};
    const uint32_t raster = nds_gpu3d_pc_raster_texture();
    if (raster && nds_gpu2d_pc_raster_frame(lcd, &layers, width)) {
        const int raster_height = kSonicRasterHeights[p.pc_raster_preset];
        const int raster_width = (width * raster_height + 96) / 192;
        auto* renderer = p.renderers[screen];
        std::array size{raster_width, raster_height};
#if defined(NDS_HAVE_SDL3)
        // The raster retains the selected resolution. Read back only the number
        // of pixels the LCD occupies, so a small viewport doesn't transfer 4K.
        SDL_FRect viewport{};
        const auto& lcd_rect = g_sonic_screen_layout.lcd[lcd];
        if (SDL_GetRenderLogicalPresentationRect(renderer, &viewport) &&
            viewport.w > 0 && viewport.h > 0) {
            size[0] = std::clamp(static_cast<int>(std::ceil(
                viewport.w * lcd_rect.w / g_sonic_screen_layout.width)), width, raster_width);
            size[1] = std::clamp(static_cast<int>(std::ceil(
                viewport.h * lcd_rect.h / g_sonic_screen_layout.height)), kScreenHeight, raster_height);
        }
#endif
        // Limit the transfer only when the governor is reducing render cost.
        // Otherwise the resolve must keep the raster's detail up to the output size.
        const bool wide_readback = width > kScreenWidth && !p.pc_gl_context;
        constexpr int high_transfer_limit = 1080;
        constexpr int reduced_transfer_limit = 560;
        const int transfer_limit = p.pc_governor_stage < 1 ? raster_height
            : wide_readback ? (raster_height > 720 ? 720 : reduced_transfer_limit)
            : high_transfer_limit;
        if (size[1] > transfer_limit) {
            size[0] = std::max(width, size[0] * transfer_limit / size[1]);
            size[1] = transfer_limit;
        }
        auto*& texture = p.raster_textures[screen];
        if (p.raster_sizes[screen] != size) {
            if (texture) SDL_DestroyTexture(texture);
            texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
                                        SDL_TEXTUREACCESS_STREAMING, size[0], size[1]);
            p.raster_sizes[screen] = texture ? size : std::array<int, 2>{};
        }
        if (texture) {
            SDL_SetTextureBlendMode(texture, foreground ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
            SDL_SetTextureScaleMode(texture, g_sonic_pc.filter == 0
                ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR);
            if (p.pc_gl_context && !p.separate &&
                nds_compute_host_pc_raster_shared() && SDL_FlushRenderer(renderer)) {
                const auto name = static_cast<unsigned int>(SDL_GetNumberProperty(
                    SDL_GetTextureProperties(texture), SDL_PROP_TEXTURE_OPENGL_TEXTURE_NUMBER, 0));
                if (name) p.raster_ready[screen] = nds_compute_host_resolve_pc_raster(
                    lcd, layers, pixels, raster, size[0], size[1], nullptr, 0, foreground,
                    g_sonic_pc.hd_textures != 0, name, p.windows[0], p.pc_gl_context);
            }
            void* destination = nullptr;
            int pitch = 0;
            if (!p.raster_ready[screen] && SDL_LockTexture(texture, nullptr, &destination, &pitch)) {
                p.raster_ready[screen] = nds_compute_host_resolve_pc_raster(
                    lcd, layers, pixels, raster, size[0], size[1], destination, pitch, foreground,
                    g_sonic_pc.hd_textures != 0);
                SDL_UnlockTexture(texture);
            }
            if (p.raster_ready[screen]) {
                if (!p.raster_success_logged) {
                    std::fprintf(stderr, "[sonic-pc] Displayed %dx%d 3D raster on LCD %d (transfer %dx%d)\n",
                                 raster_width, raster_height, lcd + 1, size[0], size[1]);
                    p.raster_success_logged = true;
                }
                return true;
            }
        }
        if (!p.raster_failure_logged) {
            std::fprintf(stderr, "[sonic-pc] Could not present the 3D raster. Using native pixels.\n");
            p.raster_failure_logged = true;
        }
    }
#else
    (void)lcd;
    (void)pixels;
    (void)width;
    (void)foreground;
#endif
    return false;
}

bool sonic_upload_2d(FrontendPresentation& p, int screen, SDL_Texture*& texture,
                     const uint32_t* pixels, int width, int height, int pitch,
                     int capacity_width = 0, int capacity_height = 0) {
    const int scale = g_sonic_pc.hd_textures ? 2 : 1;
    const int texture_width = std::max(width, capacity_width) * scale;
    const int texture_height = std::max(height, capacity_height) * scale;
    float old_width = 0, old_height = 0;
    if (!texture || !SDL_GetTextureSize(texture, &old_width, &old_height) ||
        old_width != texture_width || old_height != texture_height) {
        auto* replacement = SDL_CreateTexture(p.renderers[screen], SDL_PIXELFORMAT_ARGB8888,
            SDL_TEXTUREACCESS_STREAMING, texture_width, texture_height);
        if (!replacement) return false;
        SDL_SetTextureScaleMode(replacement, g_sonic_pc.filter == 1
            ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
        if (texture) SDL_DestroyTexture(texture);
        texture = replacement;
    }
    const SDL_Rect region{0, 0, width * scale, height * scale};
    if (scale == 2) {
        p.hd_2d_pixels.resize(static_cast<size_t>(region.w) * region.h);
        sonic_scale2x(pixels, width, height, p.hd_2d_pixels.data(), pitch);
        pixels = p.hd_2d_pixels.data();
        pitch = region.w;
    }
    return SDL_UpdateTexture(texture, &region, pixels, pitch * sizeof(uint32_t));
}

bool sonic_upload_native_texture(FrontendPresentation& p, int screen,
                                 const uint32_t* pixels, int width) {
    return sonic_upload_2d(p, screen, p.textures[screen], pixels, width, kScreenHeight, width);
}

bool sonic_upload_focus_panel(FrontendPresentation& p, const uint32_t* pixels,
                              int width, int height, int pitch) {
    return sonic_upload_2d(p, 0, p.focus_panel, pixels, width, height, pitch, 240, 126);
}

void sonic_render_focus_panel(SDL_Renderer* renderer, SDL_Texture* texture,
                             SDL_FRect source, const SDL_FRect* destination) {
    const float scale = g_sonic_pc.hd_textures ? 2.0f : 1.0f;
    source = {source.x * scale, source.y * scale, source.w * scale, source.h * scale};
    SDL_RenderTexture(renderer, texture, &source, destination);
}

void sonic_render_lcd_crop(SDL_Renderer* renderer, SDL_Texture* texture,
                          SDL_FRect source, const SDL_FRect* destination) {
    float height;
    if (!texture || !SDL_GetTextureSize(texture, nullptr, &height)) return;
    const float scale = height / kScreenHeight;
    source = {source.x * scale, source.y * scale, source.w * scale, source.h * scale};
    SDL_RenderTexture(renderer, texture, &source, destination);
}

void sonic_upload_screen(FrontendPresentation& p, int screen, int lcd, const uint32_t* pixels,
                         int width, bool edge_smoothing, bool allow_raster) {
    p.raster_ready[screen] = false;
    if (allow_raster && sonic_upload_pc_raster(p, screen, lcd, pixels, width, 0))
        return;
    if (!g_sonic_pc.hd_textures && edge_smoothing && p.edge_textures[screen] &&
        p.screen_widths[screen] == width) {
        p.edge_pixels.resize(static_cast<size_t>(width) * kScreenHeight * 4);
        sonic_scale2x(pixels, width, kScreenHeight, p.edge_pixels.data());
        p.edge_ready[screen] = SDL_UpdateTexture(p.edge_textures[screen], nullptr,
            p.edge_pixels.data(), 2 * width * sizeof(uint32_t));
        if (p.edge_ready[screen]) return;
    }
    p.edge_ready[screen] = false;
    sonic_upload_native_texture(p, screen, pixels, width);
}

const uint32_t* sonic_opening_foreground(std::vector<uint32_t>& pixels,
                                        const uint32_t* native, const uint32_t* objects) {
    // The two portraits are drawn on an opaque bitmap. Clear the white backing
    // connected to the edges while retaining white eyes, gloves and highlights.
    constexpr int width = 256;
    constexpr int height = 192;
    constexpr int count = width * height;
    const uint32_t matte = std::max({native[0], native[width - 1],
                                    native[count - width], native[count - 1]});
    if ((matte & 0x00ffffffu) < 0x00e0e0e0u) return objects;
    pixels.assign(native, native + count);
    std::array<uint16_t, count> queue;
    size_t back = 0;
    const auto enqueue = [&](int index) {
        if (pixels[index] == matte && !objects[index]) {
            pixels[index] = 0;
            queue[back++] = static_cast<uint16_t>(index);
        }
    };
    for (int x = 0; x < width; ++x) {
        enqueue(x);
        enqueue(count - width + x);
    }
    for (int y = 1; y < height - 1; ++y) {
        enqueue(y * width);
        enqueue(y * width + width - 1);
    }
    for (size_t front = 0; front < back; ++front) {
        const int index = queue[front];
        const int x = index % width;
        if (x != 0) enqueue(index - 1);
        if (x != width - 1) enqueue(index + 1);
        if (index >= width) enqueue(index - width);
        if (index < count - width) enqueue(index + width);
    }
    return pixels.data();
}

const uint32_t* sonic_special_intro_artwork(std::vector<uint32_t>& pixels,
                                            const uint32_t* native) {
    constexpr int count = kScreenWidth * kScreenHeight;
    constexpr int stripe_width = 4;
    pixels.assign(native, native + count);
    std::array<uint16_t, count> queue;
    size_t end = 0;
    const auto enqueue = [&](int index) {
        const int column = index % kScreenWidth;
        const uint32_t stripe = native[index - column];
        if (column >= stripe_width && pixels[index] && pixels[index] == stripe) {
            pixels[index] = 0;
            queue[end++] = static_cast<uint16_t>(index);
        }
    };
    for (int x = stripe_width; x < kScreenWidth; ++x) {
        enqueue(x);
        enqueue(count - kScreenWidth + x);
    }
    for (int y = 1; y < kScreenHeight - 1; ++y) {
        enqueue(y * kScreenWidth + stripe_width);
        enqueue((y + 1) * kScreenWidth - 1);
    }
    for (size_t start = 0; start < end; ++start) {
        const int index = queue[start];
        if (index % kScreenWidth > stripe_width) enqueue(index - 1);
        if (index % kScreenWidth < kScreenWidth - 1) enqueue(index + 1);
        if (index >= kScreenWidth) enqueue(index - kScreenWidth);
        if (index < count - kScreenWidth) enqueue(index + kScreenWidth);
    }
    return pixels.data();
}

void sonic_draw_special_intro(SDL_Renderer* renderer, SDL_Texture* artwork,
                              SDL_Texture* foreground, const SDL_Rect& screen,
                              const SDL_Rect& canvas, SDL_Texture* panorama) {
    const auto position = [&](SDL_FRect rect) {
        const float sx = screen.w / 256.0f;
        const float sy = screen.h / 192.0f;
        return SDL_FRect{screen.x + rect.x * sx, screen.y + rect.y * sy,
                         rect.w * sx, rect.h * sy};
    };
    const SDL_FRect striped_edge{0, 0, 4, 192};
    const SDL_FRect backdrop{float(canvas.x), float(canvas.y), float(canvas.w), float(canvas.h)};
    sonic_render_lcd_crop(renderer, artwork, striped_edge, &backdrop);
    if (panorama && canvas.w > screen.w) {
        constexpr float marquee_height = 51;
        const float left_width = float(screen.x - canvas.x);
        const float right_edge = float(screen.x + screen.w - canvas.x);
        const float right_width = canvas.w - right_edge;
        const SDL_FRect left{0, 0, left_width, marquee_height};
        const SDL_FRect right{right_edge, 0, right_width, marquee_height};
        const SDL_FRect left_target{backdrop.x, backdrop.y, left_width, marquee_height};
        const SDL_FRect right_target{backdrop.x + right_edge, backdrop.y, right_width, marquee_height};
        sonic_render_lcd_crop(renderer, panorama, left, &left_target);
        sonic_render_lcd_crop(renderer, panorama, right, &right_target);
    }
    // Only the logo is resized. The stripe pattern stays at one phase and
    // scale across the full image.
    const SDL_FRect logo{4, 39, 252, 119};
    constexpr float logo_scale = 169.0f / 256.0f;
    const SDL_FRect logo_dest = position({5 + logo.x * logo_scale, 50,
                                          logo.w * logo_scale, logo.h * logo_scale});
    sonic_render_lcd_crop(renderer, artwork, logo, &logo_dest);

    float width = 256;
    float height = 192;
    SDL_GetTextureSize(foreground, &width, &height);
    const auto draw_foreground = [&](SDL_FRect crop, SDL_FRect destination) {
        const float sx = width / 256.0f;
        const float sy = height / 192.0f;
        crop = {crop.x * sx, crop.y * sy, crop.w * sx, crop.h * sy};
        destination = position(destination);
        SDL_RenderTexture(renderer, foreground, &crop, &destination);
    };
    // Preserve the scrolling instructions and the HD model in their native
    // positions. The touch prompt moves below the logo. The DS accepts a tap
    // anywhere on this screen.
    draw_foreground({0, 0, 126, 53}, {0, 0, 126, 53});
    draw_foreground({126, 0, 130, 192}, {126, 0, 130, 192});
    draw_foreground({8, 69, 116, 113}, {39, 126, 72, 64});
}

SDL_Rect sonic_screen_rect(int screen) {
    const auto& lcd = g_sonic_screen_layout.lcd[screen];
    return SDL_Rect{lcd.x, lcd.y, lcd.w, lcd.h};
}

void sonic_draw_frame(SDL_Renderer* renderer, const SDL_Rect& screen) {
    if (g_sonic_pc.border != 2) return;
    const SDL_FRect edge{static_cast<float>(screen.x - 1), static_cast<float>(screen.y - 1),
                        static_cast<float>(screen.w + 2), static_cast<float>(screen.h + 2)};
    SDL_SetRenderDrawColor(renderer, 75, 82, 94, 255);
    SDL_RenderRect(renderer, &edge);
}
