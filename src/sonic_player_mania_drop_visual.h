// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>

// These are per-draw register values. No player state, animation pointer,
// collision box, frame buffer or asset is modified.
extern "C" uint32_t nds_sonic_drop_visual_angle(uint32_t work, uint32_t animator, uint32_t native);
extern "C" uint32_t nds_sonic_drop_visual_scale_x(uint32_t work, uint32_t animator, uint32_t native);
extern "C" uint32_t nds_sonic_drop_visual_scale_y(uint32_t work, uint32_t animator, uint32_t native);
