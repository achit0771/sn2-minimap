// mapasset.h - the baked wiki map, read back at run time.
//
// The file contains a palette, multiple independently compressed resolutions
// and Wiki points. The texture and rectangle renderers share the same reader.
// See tools/bake_map.py for the format and tools/test_mapasset.cpp for checks.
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

// The shipped raster keeps the Wiki tile orientation. The standard map
// converts game coordinates through its CRS, so row zero is the north edge.
// The legacy pixelY field in markers.json counts from the opposite edge.
inline constexpr double mapU(double xCm) { return (xCm - kMapMinX) / kMapExtentCm; }
inline constexpr double mapV(double yCm) { return (yCm - kMapMinY) / kMapExtentCm; }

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
    // Read the ladder up to the requested size. Smaller levels remain usable
    // by the rectangle renderer if the game cannot register a texture.
    bool init(int maxTexels = 4096);
    bool initAt(const wchar_t* filePath, int maxTexels = 4096);

    // Keep the Wiki layer after a successful upload, without a second CPU map.
    size_t pixelBytes() const;
    void discardPixels();

    bool ready() const { return ready_; }
    const char* error() const { return error_.c_str(); }

    int paletteCount() const { return static_cast<int>(palette_.size() / 3); }

    // Palette entry as 0xAABBGGRR (opaque) - ImGui's byte order, not R,G,B. The
    // file stores R,G,B; the conversion happens here. Out-of-range indices come
    // back as magenta so a broken sample is visible rather than silently black.
    uint32_t paletteColour(int index) const;

    int mipCount() const { return static_cast<int>(mips_.size()); }
    int mipSize(int index) const;

    // Centimetres per texel at rung `index`. The finest rung is 80 cm (0.8 m);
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

    // Raw palette indices and RGB triples used to prepare BGRA pixels.
    const uint8_t* mipPixels(int index) const;
    const uint8_t* paletteTriples() const { return palette_.data(); }

    const std::vector<MapPoint>& points() const { return points_; }

    // For diagnostics: where the file was read from.
    const wchar_t* path() const { return path_; }

private:
    bool parse(const std::vector<uint8_t>& file, int maxTexels);
    bool decompress(const uint8_t* in, size_t inBytes, uint8_t* out, size_t outBytes);

    bool ready_ = false;
    std::string error_;
    wchar_t path_[MAX_PATH] = {0};
    std::vector<uint8_t> palette_;  // RGB triples
    std::vector<MapMip> mips_;
    std::vector<MapPoint> points_;
};

}  // namespace sn2mm
