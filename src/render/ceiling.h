// ceiling.h - when a terrain surface is above the player, and how to say so.
//
// The disc can only draw the *highest* surface at each spot: GetHeightAtLocation
// answers one height per landscape family, and asking every family then keeping
// the top one is the only rule that produces a sane top-down map (measured in
// tools/probe_layers.py - the two families are two different terrains, not two
// layers of one column, and neither the location's Z nor the `source` argument
// changes the answer: tools/probe_zslice.py). So there is no way to ask "what is
// the floor 300 m below this point".
//
// What that costs the player is a specific, knowable failure: standing under an
// overhang, the disc shows the overhang and nothing else, and the reading is
// indistinguishable from an open shelf. Rather than pretend to draw caves, the
// map says the one thing it actually knows - "there is terrain above you here" -
// which is also the warning you want before surfacing into a rock.
//
// Pure functions, no ImGui and no game state, so the rule is testable without a
// running game.
#pragma once

#include <cmath>
#include <cstdint>

namespace sn2mm {

// Is the surface at `surfaceZCm` above the player by more than `warnMetres`?
//
// Strictly greater: a surface exactly at the threshold is a step you can swim
// over, and NaN (an unsampled cell) is not a ceiling. Both fall out of writing
// the comparison once instead of special-casing each caller.
inline bool ceilingOverhead(float surfaceZCm, double playerZCm, float warnMetres) {
    if (!(warnMetres > 0.0f) || !std::isfinite(surfaceZCm)) {
        return false;
    }
    const double riseCm = static_cast<double>(surfaceZCm) - playerZCm;
    return riseCm > static_cast<double>(warnMetres) * 100.0;
}

// Mix `tint` into `base` by `amount` (0..1), keeping base's alpha.
//
// Colours are 0xAABBGGRR as ImGui wants them. The point is that a warned block
// still reads as terrain: replacing the depth colour outright would throw away
// the bathymetry exactly where the player is most likely to be reading it.
inline uint32_t tintTowards(uint32_t base, uint32_t tint, float amount) {
    float t = amount;
    if (!(t >= 0.0f)) {
        t = 0.0f;
    }
    if (t > 1.0f) {
        t = 1.0f;
    }
    uint32_t out = base & 0xFF000000u;
    for (int shift = 0; shift <= 16; shift += 8) {
        const int b = static_cast<int>((base >> shift) & 0xFFu);
        const int c = static_cast<int>((tint >> shift) & 0xFFu);
        const int mixed = static_cast<int>(static_cast<float>(b) +
                                           (static_cast<float>(c) - static_cast<float>(b)) * t +
                                           0.5f);
        out |= static_cast<uint32_t>(mixed < 0 ? 0 : (mixed > 255 ? 255 : mixed)) << shift;
    }
    return out;
}

}  // namespace sn2mm
