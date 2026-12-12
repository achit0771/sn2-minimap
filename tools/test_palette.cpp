// test_palette.cpp - guards the depth ramp.
//
// Written after the ramp shipped drawing rainbow bands instead of a blue-to-black
// gradient. The defect was a sign error: the channels were interpolated in
// uint32_t, the ramp darkens with depth so `br - ar` was always negative, and the
// wraparound turned each depth band into a different saturated colour. A
// screenshot showed stripes; nothing in it said "unsigned subtraction", and the
// code read as obviously correct.
//
// So this test does not check "the colours look nice". It pins the two
// properties the wraparound violated:
//   1. brightness falls monotonically as depth increases - the whole point of a
//      depth ramp, and impossible to satisfy with a wrapped delta;
//   2. the endpoints reproduce the hand-picked stops exactly.
// It also pins the packing order, because that is the other hand-built byte
// shuffle in this file and it has been wrong before.
#include <cmath>
#include <cstdint>
#include <cstdio>

#include "render/palette.h"

namespace {

int g_failures = 0;

void checkTrue(const char* what, bool ok) {
    if (ok) {
        return;
    }
    std::printf("FAIL %s\n", what);
    ++g_failures;
}

int channel(uint32_t rgb, int shift) { return static_cast<int>((rgb >> shift) & 0xFFu); }

// Rec. 601 luma, in 0..255. The eye's weighting, so this is what "darker" means
// to the player rather than what it means to a byte comparison.
double luma(uint32_t rgb) {
    return 0.299 * channel(rgb, 16) + 0.587 * channel(rgb, 8) + 0.114 * channel(rgb, 0);
}

}  // namespace

int main() {
    // Endpoints: the ramp must reproduce the first and last hand-picked stops.
    checkTrue("shallowest depth is stop 0", sn2mm::depthRampRgb(0.0f) == sn2mm::kDepthStops[0].rgb);
    checkTrue("negative depth clamps to stop 0", sn2mm::depthRampRgb(-50.0f) == sn2mm::kDepthStops[0].rgb);
    checkTrue("NaN clamps to stop 0", sn2mm::depthRampRgb(std::nanf("")) == sn2mm::kDepthStops[0].rgb);
    checkTrue("deepest stop is held flat",
              sn2mm::depthRampRgb(2000.0f) == sn2mm::kDepthStops[sn2mm::kDepthStopCount - 1].rgb);

    // Every named stop must be reproduced exactly at its own depth; the loop in
    // depthRampRgb takes the *upper* stop of each interval, so this catches an
    // off-by-one in which pair gets interpolated.
    for (int i = 0; i < sn2mm::kDepthStopCount; ++i) {
        const sn2mm::DepthStop& s = sn2mm::kDepthStops[i];
        const uint32_t got = sn2mm::depthRampRgb(s.metres);
        if (got != s.rgb) {
            std::printf("FAIL stop %d at %.0f m: got %06X want %06X\n", i, s.metres, got, s.rgb);
            ++g_failures;
        }
    }

    // The defect. Sample the whole ramp densely and require luma to never rise as
    // depth grows. A wrapped unsigned delta fails this within the first few metres
    // of the first interval, so it is a direct guard rather than a proxy.
    {
        double previous = luma(sn2mm::depthRampRgb(0.0f));
        double worstRise = 0.0;
        float worstAt = 0.0f;
        for (float d = 0.5f; d <= 760.0f; d += 0.5f) {
            const double now = luma(sn2mm::depthRampRgb(d));
            if (now > previous + 0.5) {  // 0.5 = rounding slack between samples
                if (now - previous > worstRise) {
                    worstRise = now - previous;
                    worstAt = d;
                }
            }
            previous = now;
        }
        if (worstRise > 0.0) {
            std::printf("FAIL brightness rose by %.1f at %.1f m (rainbow banding)\n", worstRise,
                        static_cast<double>(worstAt));
            ++g_failures;
        }
    }

    // Monotone luma alone would still pass if every channel were swapped, so pin
    // the endpoints by hue: the shallow end is teal (green and blue above red)
    // and the deep end is near-black with blue dominant.
    {
        const uint32_t shallow = sn2mm::depthRampRgb(0.0f);
        checkTrue("shallow end is teal, not red",
                  channel(shallow, 8) > channel(shallow, 16) && channel(shallow, 0) > channel(shallow, 16));
        // "Dark" is bounded from both sides now. The floor is what stops a trench
        // from being drawn in the same near-black as the disc's own background
        // (0xD0100A08, luma 11.6) - the player read that as "the map stopped
        // rendering". The ceiling is what keeps the ramp a depth cue at all; a
        // deep trench drawn at mid-blue says "shallow" and is just as wrong.
        const uint32_t deep = sn2mm::depthRampRgb(700.0f);
        checkTrue("deep end is blue-dominant",
                  channel(deep, 0) > channel(deep, 8) && channel(deep, 8) >= channel(deep, 16));
        checkTrue("deep end is darker than mid-ramp",
                  luma(deep) < luma(sn2mm::depthRampRgb(150.0f)));
        checkTrue("deep end stays above the disc background",
                  luma(deep) > 2.0 * luma(0x100A08u) && luma(deep) < 60.0);
    }

    // Packing: depthColour must return 0xAABBGGRR, so the byte at bits 0..7 is the
    // ramp's red channel and the byte at 16..23 is its blue.
    {
        const uint32_t rgb = sn2mm::depthRampRgb(60.0f);
        const uint32_t packed = sn2mm::depthColour(60.0f, 1.0f);
        checkTrue("alpha is 0xFF at alpha 1", (packed >> 24) == 0xFFu);
        checkTrue("packed byte 0 is red", (packed & 0xFFu) == static_cast<uint32_t>(channel(rgb, 16)));
        checkTrue("packed byte 1 is green", ((packed >> 8) & 0xFFu) == static_cast<uint32_t>(channel(rgb, 8)));
        checkTrue("packed byte 2 is blue", ((packed >> 16) & 0xFFu) == static_cast<uint32_t>(channel(rgb, 0)));
        checkTrue("alpha 0 clears the top byte", (sn2mm::depthColour(60.0f, 0.0f) >> 24) == 0u);
        checkTrue("alpha clamps above 1", (sn2mm::depthColour(60.0f, 4.0f) >> 24) == 0xFFu);
        checkTrue("alpha clamps below 0", (sn2mm::depthColour(60.0f, -1.0f) >> 24) == 0u);
    }

    // Banding: the run-length merge only joins samples in the same band, so a band
    // index that does not increase with depth would merge unrelated rows.
    {
        checkTrue("band 0 for surface", sn2mm::depthBand(0.0f, 8.0f) == 0);
        checkTrue("band 0 for negative", sn2mm::depthBand(-3.0f, 8.0f) == 0);
        checkTrue("band rises with depth", sn2mm::depthBand(90.0f, 8.0f) > sn2mm::depthBand(10.0f, 8.0f));
        checkTrue("zero band width does not divide by zero", sn2mm::depthBand(90.0f, 0.0f) == 0);
    }

    if (g_failures != 0) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("all palette checks passed\n");
    return 0;
}
