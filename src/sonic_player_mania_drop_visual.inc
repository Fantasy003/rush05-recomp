// SPDX-License-Identifier: GPL-3.0-or-later
// Charged Drop Dash reuses the character's actual airborne model. A rapid
// rotation and compact, slightly elliptical silhouette distinguish a charged
// spin from an ordinary ball, even in a stationary jump. Scale multipliers
// keep the volume approximately constant; no flashing or palette swapping.
#include "sonic_player_mania_drop_visual.h"
#include "sonic_player_mania_platform.h"

extern "C" bool nds_sonic_mania_drop_charged(uint32_t work);

namespace sonic_drop_draw {
inline bool enabled(uint32_t work, uint32_t animator) {
    // The USA player's primary 3D animator is embedded at +0x134. Do not
    // modify the second LCD's actors, held objects, HUD, or level geometry.
    return work >= 0x02000000u && work <= 0x023ffb00u &&
           animator == work + 0x134u && nds_sonic_mania_drop_charged(work);
}
inline uint32_t scale(uint32_t native, unsigned factor) {
    // Native player scales are positive, signed Q12. Fail open on anything
    // outside the range used for a normal player's scale.
    if (!native || native > 0x10000u) return native;
    return (native * factor + 128u) >> 8;
}
}

extern "C" uint32_t nds_sonic_drop_visual_angle(uint32_t work, uint32_t animator, uint32_t native) {
    if (!sonic_drop_draw::enabled(work, animator)) return native;
    const auto tick = static_cast<uint32_t>(sonic_mania_platform::tick());
    const auto phase = 18u + (tick & 7u) * 32u;
    const bool left = (sonic_mania_platform::read_u8(work + 0x5cu) & 1u) != 0;
    return (native + (left ? 0u - phase : phase)) & 255u;
}

extern "C" uint32_t nds_sonic_drop_visual_scale_x(uint32_t work, uint32_t animator, uint32_t native) {
    return sonic_drop_draw::enabled(work, animator) ? sonic_drop_draw::scale(native, 291u) : native;
}
extern "C" uint32_t nds_sonic_drop_visual_scale_y(uint32_t work, uint32_t animator, uint32_t native) {
    return sonic_drop_draw::enabled(work, animator) ? sonic_drop_draw::scale(native, 225u) : native;
}
