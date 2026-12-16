#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
inline bool sonic_boss_panel(const uint32_t* p) {
    return p && p[76 * 256 + 20] == 0xff82e3d3u &&
        p[87 * 256 + 9] == 0xfffbfbfbu &&
        p[82 * 256 + 12] == 0xfffbfbe3u &&
        p[78 * 256 + 15] == 0xfffbfbe3u &&
        p[91 * 256 + 45] == 0xff494949u &&
        p[97 * 256 + 54] == 0xff696969u &&
        p[102 * 256 + 70] == 0xff696969u &&
        p[131 * 256 + 115] == 0xff696969u;
}
inline bool sonic_rings_panel(const uint32_t* p) {
    return p && p[27 * 256 + 51] == 0xff8ae3fbu &&
        p[28 * 256 + 86] == 0xff00aafbu &&
        p[31 * 256 + 162] == 0xff00aafbu &&
        p[21 * 256 + 205] == 0xff0051aau &&
        p[15 * 256 + 6] == 0xff000059u &&
        p[27 * 256 + 40] == 0xff000059u &&
        p[25 * 256 + 118] == 0xff000059u &&
        p[35 * 256 + 238] == 0xff001069u;
}

constexpr int kSonicStageLabelsX = 48;
constexpr int kSonicStageLabelsY = 41;
constexpr int kSonicStageLabelsWidth = 188;
constexpr int kSonicStageLabelsHeight = 106;
using SonicStageReadyLabels = std::array<uint32_t, kSonicStageLabelsWidth * kSonicStageLabelsHeight>;

inline const SonicStageReadyLabels& sonic_stage_ready_labels(const uint32_t* lcd) {
    constexpr int width = kSonicStageLabelsWidth;
    constexpr int height = kSonicStageLabelsHeight;
    constexpr int title_height = 51;
    constexpr int zone_y = 74;
    static thread_local SonicStageReadyLabels labels, previous;
    static thread_local bool cached = false;
    const auto row = [lcd](int y) {
        return lcd + (kSonicStageLabelsY + y) * 256 + kSonicStageLabelsX;
    };
    const auto same_row = [&](int y) {
        return std::equal(row(y), row(y) + width, previous.data() + y * width);
    };
    if (cached) {
        bool equal = true;
        for (int y = 0; y < title_height && equal; ++y) equal = same_row(y);
        for (int y = zone_y; y < height && equal; ++y) equal = same_row(y);
        if (equal) return labels;
    }
    // Compare both artwork regions exactly. A sampled hash can miss a
    // one-pixel change or keep the title after the zone label starts sliding.
    for (int y = 0; y < title_height; ++y)
        std::copy_n(row(y), width, previous.data() + y * width);
    for (int y = zone_y; y < height; ++y)
        std::copy_n(row(y), width, previous.data() + y * width);
    cached = true;
    labels.fill(0);
    const auto source = [&](int i) {
        return previous[i] & 0x00ffffffu;
    };
    const auto neutral = [](uint32_t rgb) {
        const int r = rgb >> 16, g = (rgb >> 8) & 255, b = rgb & 255;
        return std::max({r, g, b}) - std::min({r, g, b}) <= 24;
    };

    // The title's outline is dark neutral ink. Follow it into the gray and
    // white faces of the letters so the palette and the letter shapes survive.
    static thread_local std::array<uint16_t, width * height> queue;
    size_t end = 0;
    const auto expand = [&](int first_row, int last_row, const auto& visit) {
        for (size_t front = 0; front < end; ++front) {
            const int i = queue[front];
            const int x = i % width;
            if (x) visit(i - 1);
            if (x + 1 < width) visit(i + 1);
            if (i >= (first_row + 1) * width) visit(i - width);
            if (i < (last_row - 1) * width) visit(i + width);
        }
    };
    const auto title_pixel = [&](int i) {
        if (!labels[i] && neutral(source(i))) {
            labels[i] = 0xff000000u | source(i);
            queue[end++] = static_cast<uint16_t>(i);
        }
    };
    const auto is_title_backing = [&](int i) {
        const auto rgb = source(i);
        const int r = rgb >> 16, g = (rgb >> 8) & 255, b = rgb & 255;
        return r > 100 && g > 90 && b + 48 < std::min(r, g);
    };
    // During the slide-in and fade the entire LCD can be solid black or white.
    // Wait for the title artwork before looking for dark outlines.
    unsigned yellow = 0;
    for (int i = 0; i < title_height * width; ++i) yellow += is_title_backing(i);
    if (yellow >= width) {
        for (int i = 0; i < title_height * width; ++i)
            if (source(i) < 0x00606060u) title_pixel(i);
        expand(0, title_height, title_pixel);
    }

    // The lower label has white text over red. Remove light areas connected
    // to the crop edges, including the white decoration to the right.
    const auto white = [&](int i) {
        const auto c = source(i);
        return neutral(c) && (c & 255) >= 155;
    };
    unsigned red = 0;
    for (int i = zone_y * width; i < height * width; ++i) {
        const auto c = source(i);
        red += (c >> 16) > std::max((c >> 8) & 255, c & 255) + 64;
    }
    if (red < width) return labels;
    static thread_local std::array<bool, (height - zone_y) * width> outside;
    outside.fill(false);
    end = 0;
    const auto mark_outside = [&](int i) {
        auto& seen = outside[i - zone_y * width];
        if (!seen && white(i)) {
            seen = true;
            queue[end++] = static_cast<uint16_t>(i);
        }
    };
    for (int x = 0; x < width; ++x) {
        mark_outside(zone_y * width + x);
        mark_outside((height - 1) * width + x);
    }
    for (int y = zone_y + 1; y + 1 < height; ++y) {
        mark_outside(y * width);
        mark_outside(y * width + width - 1);
    }
    expand(zone_y, height, mark_outside);

    // A one-pixel dark outline replaces the red shadow for white-on-white legibility.
    for (int i = zone_y * width; i < height * width; ++i) {
        if (!white(i) || outside[i - zone_y * width]) continue;
        labels[i] = 0xff000000u | source(i);
        const int x = i % width;
        if (x && !labels[i - 1]) labels[i - 1] = 0xff242424u;
        if (x + 1 < width && !labels[i + 1]) labels[i + 1] = 0xff242424u;
        if (i >= (zone_y + 1) * width && !labels[i - width]) labels[i - width] = 0xff242424u;
        if (i < (height - 1) * width && !labels[i + width]) labels[i + width] = 0xff242424u;
    }
    return labels;
}
