// test_ceiling.cpp - guards "is there terrain above the player".
//
// The disc draws only the topmost surface, because GetHeightAtLocation answers
// one height per landscape family and nothing else (measured: tools/probe_layers.py,
// tools/probe_zslice.py). So an overhang and an open shelf produce the same
// picture, and the only fix available is to say out loud which blocks are
// overhead. This test pins the two things that decide whether that statement is
// true:
//   1. the threshold compares the surface against the player, in the right units
//      and the right direction - a sign flip here would tint the water below the
//      player, which is every block on the disc;
//   2. NaN is not a ceiling. The grid has holes while it fills in, and a hole
//      that reads as "overhead" would paint most of a fresh session amber.
//
// It also pins the tint blend, because it is hand-built byte arithmetic in
// 0xAABBGGRR - the same shape of code that shipped a rainbow depth ramp.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>

#include "render/ceiling.h"

using sn2mm::ceilingOverhead;
using sn2mm::tintTowards;

namespace {

int g_failures = 0;

void checkTrue(const char* what, bool ok) {
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++g_failures;
    }
}

int channel(uint32_t c, int shift) { return static_cast<int>((c >> shift) & 0xFFu); }

void testThreshold() {
    // 6 m above a player at -30 m is a surface at -24 m: overhead.
    checkTrue("6 m up is overhead at a 5 m threshold",
              ceilingOverhead(-2400.0f, -3000.0, 5.0f));
    // 4.99 m up is not.
    checkTrue("4.99 m up is not overhead at a 5 m threshold",
              !ceilingOverhead(-2501.0f, -3000.0, 5.0f));
    // Exactly at the threshold is not overhead: a step you can swim over.
    checkTrue("exactly at the threshold is not overhead",
              !ceilingOverhead(-2500.0f, -3000.0, 5.0f));

    // The floor below the player must never be overhead, however deep it is.
    checkTrue("a floor 300 m below is not overhead",
              !ceilingOverhead(-33000.0f, -3000.0, 5.0f));
    checkTrue("a floor 300 m below is not overhead at a 0 m threshold",
              !ceilingOverhead(-33000.0f, -3000.0, 0.0f));

    // A surface above the player by a lot is overhead even at a large threshold.
    checkTrue("120 m up is overhead at a 100 m threshold",
              ceilingOverhead(-18000.0f, -30000.0, 100.0f));
    checkTrue("120 m up is not overhead at a 200 m threshold",
              !ceilingOverhead(-18000.0f, -30000.0, 200.0f));
}

void testNaN() {
    // An unsampled cell is not a ceiling. This is the one that matters: the grid
    // starts empty and fills outward, so on a fresh world nearly every cell is
    // NaN for the first seconds.
    checkTrue("NaN is not overhead",
              !ceilingOverhead(std::nanf(""), -3000.0, 5.0f));
    checkTrue("+inf is not overhead",
              !ceilingOverhead(std::numeric_limits<float>::infinity(), -3000.0, 5.0f));
    checkTrue("-inf is not overhead",
              !ceilingOverhead(-std::numeric_limits<float>::infinity(), -3000.0, 5.0f));
}

void testDisabled() {
    // A threshold of zero or less turns the feature off rather than making every
    // surface overhead - the config file accepts 0 and the old default would
    // otherwise light up the whole disc.
    checkTrue("a 0 m threshold disables the check",
              !ceilingOverhead(1000.0f, -3000.0, 0.0f));
    checkTrue("a negative threshold disables the check",
              !ceilingOverhead(1000.0f, -3000.0, -5.0f));
}

void testTint() {
    const uint32_t base = 0xFF102030u;   // A=FF B=10 G=20 R=30
    const uint32_t tint = 0xFF30B0FFu;   // A=FF B=30 G=B0 R=FF

    // amount 0 keeps the base exactly.
    checkTrue("tint 0 leaves the base alone", tintTowards(base, tint, 0.0f) == base);
    // amount 1 replaces the colour but keeps the base's alpha.
    const uint32_t full = tintTowards(base, tint, 1.0f);
    checkTrue("tint 1 takes the tint's colour",
              channel(full, 0) == channel(tint, 0) && channel(full, 8) == channel(tint, 8) &&
                  channel(full, 16) == channel(tint, 16));
    checkTrue("tint keeps the base alpha", channel(full, 24) == channel(base, 24));

    // A translucent base keeps its own alpha through the blend.
    const uint32_t translucent = tintTowards(0x80102030u, tint, 0.55f);
    checkTrue("a translucent base keeps its alpha", channel(translucent, 24) == 0x80);

    // Half way is between the two on every channel, and never wraps.
    const uint32_t half = tintTowards(base, tint, 0.5f);
    for (int shift = 0; shift <= 16; shift += 8) {
        const int b = channel(base, shift);
        const int c = channel(tint, shift);
        const int h = channel(half, shift);
        checkTrue("a half blend lands between the endpoints",
                  h >= (b < c ? b : c) && h <= (b < c ? c : b));
    }

    // Out-of-range amounts clamp instead of producing garbage.
    checkTrue("a negative amount clamps to the base", tintTowards(base, tint, -3.0f) == base);
    checkTrue("an amount above 1 clamps to the tint",
              channel(tintTowards(base, tint, 9.0f), 0) == channel(tint, 0));
    // NaN amount must not escape into the colour: it clamps to 0, not to 255.
    checkTrue("a NaN amount clamps to the base", tintTowards(base, tint, std::nanf("")) == base);
}

}  // namespace

int main() {
    testThreshold();
    testNaN();
    testDisabled();
    testTint();
    if (g_failures == 0) {
        std::printf("PASS: ceiling warning\n");
        return 0;
    }
    std::printf("%d failure(s)\n", g_failures);
    return 1;
}
