// test_mapasset.cpp - guards the reader against the baker.
//
// assets/sn2map.bin is produced by tools/bake_map.py + tools/bake_compress.cpp and
// read by src/render/mapasset.cpp. The two are separate programs in separate
// languages, so nothing makes them agree except this test: it parses the real
// shipped file and asserts the values that the drawing code is about to trust.
//
// What is asserted is deliberately narrow. The layout (magic, version, block
// sizes, the stored-versus-packed marker, the marker record's unaligned u16
// length field) is pinned here because a mismatch produces a silently garbage
// map, not a crash. The *orientation* of the grid is not assertable from the file
// alone - it is pinned by tools/wikimap/_probe_affine.py, which fits the wiki
// projection against 8135 markers, and by comparing the drawn map against the
// wiki page on screen.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <set>

#include "render/mapasset.h"

namespace {

int g_failures = 0;

void checkTrue(const char* what, bool ok) {
    if (ok) {
        return;
    }
    std::printf("FAIL %s\n", what);
    ++g_failures;
}

void checkNear(const char* what, double got, double want, double tol) {
    if (std::fabs(got - want) <= tol) {
        return;
    }
    std::printf("FAIL %s: got %.4f want %.4f\n", what, got, want);
    ++g_failures;
}

}  // namespace

int main(int argc, char** argv) {
    // The build runs this from the repository root, so the relative path is the
    // one that works without a copy step. A path argument overrides it.
    const char* path = (argc > 1) ? argv[1] : "assets/sn2map.bin";

    // _wfopen needs wide characters and the path is ASCII here.
    wchar_t wide[512] = {0};
    const size_t len = std::strlen(path);
    if (len >= 512) {
        std::printf("FAIL path too long\n");
        return 1;
    }
    for (size_t i = 0; i < len; ++i) wide[i] = static_cast<wchar_t>(path[i]);

    sn2mm::MapAsset& map = sn2mm::mapAsset();
    if (!map.initAt(wide)) {
        // A missing bake is a legitimate state for a fresh checkout, but this test
        // only exists to check the file, so it fails rather than skipping: a
        // skipped test that never runs is how the two sides drift apart.
        std::printf("FAIL could not load %s: %s\n", path, map.error());
        return 1;
    }

    checkTrue("six rungs", map.mipCount() == 6);
    checkTrue("palette has 256 entries", map.paletteCount() == 256);

    // The palette's channel order. This is the one property of the map that no
    // other check in this file can catch: a swapped red and blue still yields 64
    // plausible colours, still samples in range, still draws. It only looks wrong.
    // It did look wrong for weeks - the wiki's blue water came out brown.
    //
    // So read the palette bytes straight out of the file (magic, then version,
    // mip count, palette count, then R,G,B triples) and assert that
    // paletteColour() puts them where ImGui expects: red in the low byte, blue at
    // bit 16. Comparing against the file, not against a hand-written constant,
    // means the assertion keeps working if the bake is re-palettised.
    {
        std::FILE* raw = std::fopen(path, "rb");
        checkTrue("the asset opens for the palette check", raw != nullptr);
        unsigned char head[16] = {0};
        const bool headOk = raw != nullptr && std::fread(head, 1, sizeof(head), raw) == sizeof(head);
        checkTrue("the asset has a header", headOk);
        if (headOk) {
            // magic(4) then version, mip count, palette count - little endian,
            // so the palette count is the fourth word.
            const uint32_t paletteCount = static_cast<uint32_t>(head[12]) |
                                          (static_cast<uint32_t>(head[13]) << 8) |
                                          (static_cast<uint32_t>(head[14]) << 16) |
                                          (static_cast<uint32_t>(head[15]) << 24);
            checkTrue("header palette count matches the reader", paletteCount == 256);

            unsigned char rgb[256 * 3] = {0};
            const size_t want = paletteCount * 3;
            const bool bodyOk = std::fread(rgb, 1, want, raw) == want;
            checkTrue("the palette body reads", bodyOk);
            if (bodyOk) {
                bool orderOk = true;
                int firstBad = -1;
                for (uint32_t i = 0; i < paletteCount; ++i) {
                    const uint32_t packed = map.paletteColour(static_cast<int>(i));
                    const uint32_t red = packed & 0xFFu;
                    const uint32_t green = (packed >> 8) & 0xFFu;
                    const uint32_t blue = (packed >> 16) & 0xFFu;
                    if (red != rgb[i * 3] || green != rgb[i * 3 + 1] || blue != rgb[i * 3 + 2]) {
                        orderOk = false;
                        if (firstBad < 0) firstBad = static_cast<int>(i);
                    }
                }
                checkTrue("palette red sits in the low byte and blue at bit 16", orderOk);
                if (!orderOk) {
                    const uint32_t bad = map.paletteColour(firstBad);
                    std::printf("  entry %d: file R,G,B = %u,%u,%u  packed = R%u G%u B%u\n", firstBad,
                                rgb[firstBad * 3], rgb[firstBad * 3 + 1], rgb[firstBad * 3 + 2],
                                bad & 0xFFu, (bad >> 8) & 0xFFu, (bad >> 16) & 0xFFu);
                }
            }
        }
        if (raw != nullptr) std::fclose(raw);
    }

    // The ladder ascends and doubles. A rung out of order would make
    // mipForMetresPerPixel choose the wrong one, which looks like blur, not a bug.
    int previous = 0;
    for (int i = 0; i < map.mipCount(); ++i) {
        const int size = map.mipSize(i);
        checkTrue("rung ascends", size > previous);
        checkTrue("rung doubles", i == 0 || size == previous * 2);
        previous = size;
        checkNear("cm per texel", map.cmPerTexel(i), sn2mm::kMapExtentCm / size, 1e-6);
    }
    checkTrue("finest rung is 4096", map.mipSize(map.mipCount() - 1) == 4096);

    // Which rung a view scale asks for. The numbers come from _probe_ladder.py:
    // 205 cm/px shows the whole map on a 1600 px screen, 45 cm/px is a region and
    // 12 cm/px is the local view. One texel is meant to cover an 8 px block, not a
    // pixel, so the target grid is 8x coarser than the screen.
    checkTrue("whole map uses 256", map.mipForMetresPerPixel(2.05) == 1);
    checkTrue("region uses 1024", map.mipForMetresPerPixel(0.45) == 3);
    checkTrue("local zoom uses the finest rung", map.mipForMetresPerPixel(0.12) == 5);
    checkTrue("absurd zoom is clamped", map.mipForMetresPerPixel(0.0001) == 5);
    checkTrue("zoomed far out is clamped", map.mipForMetresPerPixel(1000.0) == 0);

    // Out-of-range sampling must say so rather than read past the grid: the
    // player can stand outside the wiki map's square.
    checkTrue("west of the map", map.sample(sn2mm::kMapMinX - 1000.0, 400000.0, 4) == -1);
    checkTrue("east of the map", map.sample(sn2mm::kMapMaxX + 1000.0, 400000.0, 4) == -1);
    checkTrue("south of the map", map.sample(-200000.0, sn2mm::kMapMinY - 1000.0, 4) == -1);
    checkTrue("north of the map", map.sample(-200000.0, sn2mm::kMapMaxY + 1000.0, 4) == -1);

    // Every corner must land inside the grid. Off by one cell here shows up as a
    // one-pixel seam of background at the map's edge, which is easy to miss.
    const double corners[4][2] = {
        {sn2mm::kMapMinX, sn2mm::kMapMinY},
        {sn2mm::kMapMaxX - 1.0, sn2mm::kMapMinY},
        {sn2mm::kMapMinX, sn2mm::kMapMaxY - 1.0},
        {sn2mm::kMapMaxX - 1.0, sn2mm::kMapMaxY - 1.0},
    };
    for (const auto& corner : corners) {
        const int index = map.sample(corner[0], corner[1], 4);
        checkTrue("corner inside the grid", index >= 0 && index < map.paletteCount());
    }

    // A cell index is a palette entry, so a value past the palette means a
    // corrupted block decoded "successfully".
    for (int i = 0; i < 400; ++i) {
        const double x = sn2mm::kMapMinX + (sn2mm::kMapExtentCm * i) / 400.0;
        for (int j = 0; j < 400; ++j) {
            const double y = sn2mm::kMapMinY + (sn2mm::kMapExtentCm * j) / 400.0;
            const int index = map.sample(x, y, 4);
            if (index < 0 || index >= map.paletteCount()) {
                std::printf("FAIL sample (%d,%d) index %d\n", i, j, index);
                ++g_failures;
                i = 400;
                break;
            }
        }
    }

    // The marker block: count, category range, non-empty names, coordinates inside
    // the map. The wiki dump has more than 8000 markers of all kinds and
    // load_markers() keeps only the five nav-layer groups, so the count is in the
    // hundreds - a wildly different number means the category mapping drifted.
    const auto& points = map.points();
    checkTrue("markers loaded", points.size() > 300 && points.size() < 2000);
    std::printf("markers: %zu\n", points.size());

    std::set<int> categories;
    bool namesOk = true;
    bool coordsOk = true;
    for (const auto& point : points) {
        if (point.category >= sn2mm::kMapCategoryCount) categories.insert(100);
        categories.insert(point.category);
        if (point.name.empty() || point.name.find('\0') != std::string::npos) namesOk = false;
        if (point.xCm < sn2mm::kMapMinX || point.xCm > sn2mm::kMapMaxX) coordsOk = false;
        if (point.yCm < sn2mm::kMapMinY || point.yCm > sn2mm::kMapMaxY) coordsOk = false;
    }
    checkTrue("marker names are whole", namesOk);
    checkTrue("markers are inside the map", coordsOk);
    checkTrue("categories stay in range", categories.count(100) == 0);
    checkTrue("several categories present", categories.size() >= 3);

    // A u16 length read at the wrong offset (the record is packed with '<', so the
    // length follows the category byte with no padding) shows up as names that
    // start with garbage or run into the next record.
    std::printf("first marker: %s (%.0f, %.0f)\n", points.empty() ? "?" : points[0].name.c_str(),
                points.empty() ? 0.0 : points[0].xCm, points.empty() ? 0.0 : points[0].yCm);

    if (g_failures == 0) {
        std::printf("mapasset: all checks passed\n");
    }
    return g_failures == 0 ? 0 : 1;
}
