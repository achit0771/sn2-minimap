// mapasset.h - the baked wiki map, read back at run time.
//
// The mod cannot decode a PNG, a webp or anything else: the draw path has no
// texture API (see render/draw.h - Painter speaks rects, circles and lines, and
// ImDrawList::AddImage is deliberately not among them). So the map ships as what
// the renderer can actually paint - one palette index per sample, at a ladder of
// resolutions - and tools/bake_map.py is what produces it. The layout of the file
// is documented there; this file is the reader, and tools/test_mapasset.cpp is
// what fails when the two stop agreeing.
//
// Two facts about the file that the reader depends on and the baker is built
// around:
//
//   * every block may be stored raw or MSZIP'd, and the only marker is
//     storedBytes == rawBytes. A block that compressed to its own size or larger
//     is stored as-is, so the comparison is exact, not a heuristic.
//   * MSZIP is only readable through the Windows compression API. Python's zlib
//     cannot produce a frame that API accepts (NOTES.md, "Why the map is baked
//     in C++"), which is why the baker is a second program rather than a few
//     lines in the bake script.
#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace sn2mm {

// The wiki map covers one square of the world, 327,680 cm on a side. These are
// the corners tools/wikimap/markers.json states and _probe_affine.py confirms to
// a hundredth of a pixel against 8135 markers, so they are not a guess that can
// be re-derived here differently: every projection in this mod goes through them.
inline constexpr double kMapMinX = -386840.0;
inline constexpr double kMapMinY = 268460.0;
inline constexpr double kMapMaxX = -59160.0;
inline constexpr double kMapMaxY = 596140.0;
inline constexpr double kMapExtentCm = 327680.0;

// Category order is the baker's (CATEGORY_ORDER in bake_map.py) and is encoded
// as the byte in the file, so it cannot be reordered without rebaking.
inline constexpr int kMapCategoryCount = 5;

// Colour per category, 0xAABBGGRR. Picked to stay apart over desert sand and
// ocean blue: amber for places, cyan for tech, violet for comms, red for the
// things that want to eat you, grey for everything else.
inline constexpr uint32_t kMapCategoryColour[kMapCategoryCount] = {
    0xFF30C0F0,  // 地点   amber
    0xFFFFC040,  // 科技   cyan
    0xFFC060E0,  // 通讯   violet
    0xFF4040E0,  // 利维坦类 red
    0xFFB0B0B0,  // 其他   grey
};

inline const char* mapCategoryName(int index) {
    static const char* const kNames[kMapCategoryCount] = {"places", "tech", "comms", "leviathan",
                                                          "other"};
    return (index >= 0 && index < kMapCategoryCount) ? kNames[index] : "?";
}

// One point from the wiki dump: world centimetres (the same space the game's own
// telemetry uses), a category byte and a UTF-8 name. Copied out of the file at
// load, so drawing never walks the packed buffer.
struct MapPoint {
    float xCm = 0.0f;
    float yCm = 0.0f;
    uint8_t category = 0;
    std::string name;
};

// One rung of the resolution ladder.
struct MapMip {
    int size = 0;  // grid is size x size
    std::vector<uint8_t> pixels;
};

class MapAsset {
public:
    // Locates sn2map.bin beside the DLL, parses the header and decompresses
    // every block. Returns false and fills error() when the file is missing or
    // does not parse; the caller then draws the plain background instead of a
    // map, which is a graceful state and not a crash.
    //
    // Decompression happens here, once, rather than per frame: the full ladder is
    // 5.5 MB of raw pixels and a few milliseconds of work, which is a stall worth
    // paying once at startup and not on the frame the player first presses M.
    bool init();

    // Same, from an explicit path. init() is this with sn2map.bin beside the
    // DLL; the test uses it so the assertion runs against the shipped file
    // without a copy step.
    bool initAt(const wchar_t* filePath);

    bool ready() const { return ready_; }
    const char* error() const { return error_.c_str(); }

    int paletteCount() const { return static_cast<int>(palette_.size() / 3); }

    // Palette entry as 0xAABBGGRR (opaque) - ImGui's byte order, not R,G,B. The
    // file stores R,G,B; the conversion happens here. Out-of-range indices come
    // back as magenta so a broken sample is visible rather than silently black.
    uint32_t paletteColour(int index) const;

    int mipCount() const { return static_cast<int>(mips_.size()); }
    int mipSize(int index) const;

    // Centimetres per texel at rung `index`. The finest rung is 160 cm (1.6 m);
    // each coarser rung doubles it.
    double cmPerTexel(int index) const;

    // The rung to sample at a given view scale.
    //
    // The rule is not "one texel per screen pixel": the draw path paints one
    // rectangle per run of equal colour, so a grid as fine as the screen would
    // mean a rectangle per pixel - millions of them. The rungs were baked so that
    // one texel is about one screen *block* (8 px, the same block terrain_draw
    // uses), which keeps the rectangle count in the low tens of thousands. See
    // tools/wikimap/_probe_ladder.py for where the ladder came from.
    int mipForMetresPerPixel(double metresPerPixel) const;

    // Palette index at a world position, or -1 when the point is off the map.
    int sample(double xCm, double yCm, int mip) const;

    // Rung for a given screen block size. mipForMetresPerPixel() assumes an
    // 8 px block, which is what terrain_draw samples at; the fullscreen map can
    // afford a coarser block (it trades detail for rectangles), and picking the
    // rung for the block it actually uses is what keeps the rectangle count
    // down when it does.
    int mipForBlockSize(double metresPerPixel, double blockPx) const;

    // Raw access for the texture upload: the rung's palette indices, and the
    // palette itself as R,G,B triples exactly as the file stores them.
    //
    // Both are exposed rather than folded into a "give me BGRA" helper because
    // the byte order a texture wants is the renderer's business, not the
    // asset's: render/texture.cpp expands these, and the palette order there is
    // the one the shipped file actually uses (B,G,R - see paletteColour).
    const uint8_t* mipPixels(int index) const;
    const uint8_t* paletteTriples() const { return palette_.data(); }

    const std::vector<MapPoint>& points() const { return points_; }

    // For diagnostics: where the file was read from.
    const wchar_t* path() const { return path_; }

private:
    bool parse(const std::vector<uint8_t>& file);
    bool decompress(const uint8_t* in, size_t inBytes, uint8_t* out, size_t outBytes);

    bool ready_ = false;
    std::string error_;
    wchar_t path_[MAX_PATH] = {0};
    std::vector<uint8_t> palette_;  // RGB triples
    std::vector<MapMip> mips_;
    std::vector<MapPoint> points_;
};

// The one instance the drawing code reads. init() is idempotent.
MapAsset& mapAsset();

}  // namespace sn2mm
