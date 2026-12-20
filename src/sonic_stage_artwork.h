// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

// Only the verified USA revision can initialize this atlas. The source
// pixels stay in the player's ROM and are never packaged with the runtime.
struct SonicStageArtwork {
    static constexpr int width = 56, height = 36;
    static constexpr int reticle_size = 36;
    static constexpr int spark_size = 16;
    static constexpr int spark_column = 40;
    std::array<uint32_t, width * height> pixels{};
    bool ready = false;

    void load(const uint8_t* rom, size_t size) {
        ready = false;
        if (size != 0x4000000u) return;

        // ac_spst_efct.bac supplies a linear 4bpp 64x64 texture. Use the
        // occupied 36x36 frame, discarding the transparent texture padding.
        constexpr size_t lock_texture = 0x54e160, lock_palette = 0x54a33c;
        // The same two tiled cels used by the guest's white sparkle effects.
        constexpr std::array<size_t, 2> spark_texture{0x4075c8, 0x406f68};
        constexpr size_t spark_palette = 0x3c8808;
        const auto index = [&](size_t source, int pixel) {
            return (rom[source + pixel / 2] >> ((pixel & 1) * 4)) & 15u;
        };
        const auto color = [&](size_t palette, unsigned entry) {
            return uint32_t{rom[palette + 2 * entry]} |
                (uint32_t{rom[palette + 2 * entry + 1]} << 8);
        };
        const auto expand = [](uint32_t channel) { return (channel << 3) | (channel >> 2); };
        for (int y = 0; y < reticle_size; ++y) {
            for (int x = 0; x < reticle_size; ++x) {
                const auto entry = index(lock_texture, (y + 2) * 64 + x + 2);
                const auto c = color(lock_palette, entry);
                pixels[y * width + x] = entry ? 0xff000000u | (expand(c & 31u) << 16) |
                    (expand((c >> 5) & 31u) << 8) | expand((c >> 10) & 31u) : 0;
            }
        }
        for (size_t cel = 0; cel < spark_texture.size(); ++cel) {
            for (int y = 0; y < spark_size; ++y) {
                for (int x = 0; x < spark_size; ++x) {
                    const int tile = (y / 8) * 2 + x / 8;
                    const auto entry = index(spark_texture[cel], tile * 64 + (y & 7) * 8 + (x & 7));
                    const auto c = color(spark_palette, entry);
                    const uint32_t light = expand(c & 31u);
                    pixels[(cel * spark_size + y) * width + spark_column + x] = entry
                        ? 0xff000000u | (light * 0x010101u)
                        : 0;
                }
            }
        }
        ready = true;
    }
};

inline SonicStageArtwork g_sonic_stage_artwork;
