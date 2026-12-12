// palette.h - the colour of the sea floor at a given depth.
//
// Kept out of the drawing code and free of ImGui so it can be reasoned about (and
// eventually tested) on its own: this is the second place in the mod where a
// packed colour is built by hand, and the first one taught that the channel
// order in a literal is not obvious.
//
// The ramp is deliberately a *depth* ramp, not a height ramp. Water depth is
// what the player is judging - "that gap is 40 m down, I can free-dive that" -
// and it is also what makes the map readable at a glance: the shallow shelf
// glows, the trench goes black, and the gradient direction tells you which way
// is up without a legend.
#pragma once

#include <cmath>
#include <cstdint>

namespace sn2mm {

// Stops, shallow to deep. Depth is metres below the surface (positive down).
// Colours are 0xRRGGBB, untinted; the packing into ImGui's 0xAABBGGRR happens
// once, at the end.
struct DepthStop {
    float metres;
    uint32_t rgb;
};

// Teal shelf -> blue slope -> near-black trench. Six stops is enough for a
// smooth gradient over 600 m and few enough that the hand-picked values stay
// hand-checkable; more stops mostly encode noise in the heightfield.
// The deep half was lifted after the disc shipped looking half-unrendered. The
// player was hovering over a 282 m bottom, the ramp drew it at luma 33 against a
// disc background of luma 11, and on a monitor that reads as "the map stopped
// drawing" rather than "the water is deep". A depth ramp still has to go dark -
// that is the whole signal - but it has to stay *blue* while it does, so the
// floor of the ramp is now a readable navy instead of near-black. Anything
// darker than this and the player cannot tell deep water from no data, which is
// the one confusion this palette must never create.
inline constexpr DepthStop kDepthStops[] = {
    {0.0f, 0x6FD6C8},    // sunlit sand: pale teal
    {20.0f, 0x3FB4B4},   // shallow reef
    {60.0f, 0x2A7FA8},   // shelf edge
    {150.0f, 0x26679E},  // open slope
    {320.0f, 0x17457A},  // deep water
    {700.0f, 0x0C2244},  // trench: dark, but still blue
};
inline constexpr int kDepthStopCount = sizeof(kDepthStops) / sizeof(kDepthStops[0]);

// One channel of the ramp, rounded to nearest.
//
// The rounding is floor(v + 0.5) rather than (int)(v + 0.5): v can be negative
// while the ramp descends, and truncation toward zero then rounds the wrong way,
// which shifts every stop by one and makes each band a slightly different colour
// from its neighbour. That is subtle enough to read as a rendering artefact
// instead of a bug, so it is worth doing explicitly.
inline int lerpChannel(int a, int b, float t) {
    const float v = static_cast<float>(a) + static_cast<float>(b - a) * t;
    return static_cast<int>(std::floor(v + 0.5f));
}

// Colour at a depth, as 0x00RRGGBB. Below the last stop the ramp is held flat
// rather than extrapolated: extrapolating a subtractive ramp goes negative and
// wraps into a bright colour exactly where it should be darkest.
inline uint32_t depthRampRgb(float depthMetres) {
    if (!(depthMetres > kDepthStops[0].metres)) {  // also catches NaN
        return kDepthStops[0].rgb;
    }
    for (int i = 1; i < kDepthStopCount; ++i) {
        if (depthMetres <= kDepthStops[i].metres) {
            const DepthStop& a = kDepthStops[i - 1];
            const DepthStop& b = kDepthStops[i];
            const float span = b.metres - a.metres;
            const float t = span > 0.0f ? (depthMetres - a.metres) / span : 0.0f;
            // Signed, deliberately. The ramp darkens as it deepens, so br < ar in
            // every channel of every stop: `br - ar` in uint32_t wraps to about
            // four billion, and multiplying that by t produces a different
            // garbage colour per band - which is exactly the rainbow banding this
            // used to draw. The delta has to be able to go negative.
            const int ar = static_cast<int>((a.rgb >> 16) & 0xFFu);
            const int ag = static_cast<int>((a.rgb >> 8) & 0xFFu);
            const int ab = static_cast<int>(a.rgb & 0xFFu);
            const int br = static_cast<int>((b.rgb >> 16) & 0xFFu);
            const int bg = static_cast<int>((b.rgb >> 8) & 0xFFu);
            const int bb = static_cast<int>(b.rgb & 0xFFu);
            const int r = lerpChannel(ar, br, t);
            const int g = lerpChannel(ag, bg, t);
            const int bl = lerpChannel(ab, bb, t);
            return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) |
                   static_cast<uint32_t>(bl);
        }
    }
    return kDepthStops[kDepthStopCount - 1].rgb;
}

// Pack for ImGui: 0xAABBGGRR, alpha from `alpha` (0..1).
//
// The swap is the whole reason this function exists next to the ramp: the ramp
// is written in the order a person reads a hex colour, ImGui wants the opposite,
// and doing that conversion inline at the call site is how red and blue got
// exchanged in the marker tints once.
inline uint32_t depthColour(float depthMetres, float alpha) {
    const uint32_t rgb = depthRampRgb(depthMetres);
    float a = alpha;
    if (!(a >= 0.0f)) {
        a = 0.0f;
    }
    if (a > 1.0f) {
        a = 1.0f;
    }
    const uint32_t r = (rgb >> 16) & 0xFFu;
    const uint32_t g = (rgb >> 8) & 0xFFu;
    const uint32_t b = rgb & 0xFFu;
    return (static_cast<uint32_t>(a * 255.0f + 0.5f) << 24) | (b << 16) | (g << 8) | r;
}

// Which band a depth falls in. Run-length merging in the renderer only merges
// samples that land in the same band, so this is what turns a smooth slope into
// a manageable number of quads - and, as a side effect, into the contour bands a
// bathymetric chart has anyway.
inline int depthBand(float depthMetres, float bandMetres) {
    if (!(depthMetres > 0.0f)) {
        return 0;
    }
    if (bandMetres <= 0.0f) {
        return 0;
    }
    const int band = static_cast<int>(depthMetres / bandMetres);
    return band > 100000 ? 100000 : band;
}

}  // namespace sn2mm
