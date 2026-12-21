// mapasset.cpp - reads assets/sn2map.bin, the baked wiki map.
//
// The file's layout is defined by tools/bake_map.py (staging) and
// tools/bake_compress.cpp (packing); the two are read together or not at all.
// Everything here is a faithful transcription of that layout, plus the one piece
// of arithmetic the drawing code needs: which rung of the ladder to sample.

// compressapi.h is empty unless the target version is at least Windows 8: the
// whole API sits behind `#if NTDDI_VERSION >= 0x06020000` in the MinGW header,
// and the default for this toolchain is older than that. These have to come
// before windows.h is pulled in anywhere, so they are the first thing in the
// translation unit. The plugin does not run on anything before Windows 10, so
// declaring a floor of Windows 10 here costs nothing.
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x0A000000
#endif

#include "render/mapasset.h"

#include <compressapi.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <utility>

#include "util/log.h"

namespace sn2mm {
namespace {

constexpr char kMagic[4] = {'S', 'N', '2', 'M'};
constexpr uint32_t kVersion = 1;
constexpr const wchar_t* kFileName = L"sn2map.bin";

// Little-endian reads. The file is produced on the same machine family and the
// format is pinned by a magic and a version, so a byte-order check would be
// ceremony rather than safety.
struct Cursor {
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t at = 0;
    bool ok = true;

    bool need(size_t n) const { return ok && at + n <= size; }

    uint32_t u32() {
        if (!need(4)) {
            ok = false;
            return 0;
        }
        const uint32_t v = static_cast<uint32_t>(data[at]) |
                           (static_cast<uint32_t>(data[at + 1]) << 8) |
                           (static_cast<uint32_t>(data[at + 2]) << 16) |
                           (static_cast<uint32_t>(data[at + 3]) << 24);
        at += 4;
        return v;
    }

    const uint8_t* bytes(size_t n) {
        if (!need(n)) {
            ok = false;
            return nullptr;
        }
        const uint8_t* p = data + at;
        at += n;
        return p;
    }

    void skip(size_t n) {
        if (need(n)) at += n;
        else ok = false;
    }
};

}  // namespace

bool MapAsset::init(int maxTexels) {
    if (ready_) return true;

    const wchar_t* dir = moduleDirectory();
    if (dir == nullptr || dir[0] == L'\0') {
        error_ = "module directory unknown";
        SN2MM_WARN("map: %s", error_.c_str());
        return false;
    }

    std::wstring path(dir);
    path += L"\\";
    path += kFileName;
    if (path.size() >= MAX_PATH) {
        error_ = "asset path too long";
        SN2MM_WARN("map: %s", error_.c_str());
        return false;
    }
    return initAt(path.c_str(), maxTexels);
}

bool MapAsset::initAt(const wchar_t* filePath, int maxTexels) {
    if (ready_) return true;
    error_.clear();

    FILE* file = _wfopen(filePath, L"rb");
    if (file == nullptr) {
        // Not an error worth a warning on its own: a build without the bake step
        // is a normal state and the mod draws its plain background instead.
        error_ = "sn2map.bin not found";
        SN2MM_INFO("map: no basemap at the expected path, drawing without one");
        return false;
    }

    const size_t pathLen = wcslen(filePath);
    if (pathLen >= MAX_PATH) {
        std::fclose(file);
        error_ = "asset path too long";
        SN2MM_WARN("map: %s", error_.c_str());
        return false;
    }
    std::memcpy(path_, filePath, (pathLen + 1) * sizeof(wchar_t));

    std::fseek(file, 0, SEEK_END);
    const long length = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    if (length <= 0 || length > 64 * 1024 * 1024) {
        std::fclose(file);
        error_ = "sn2map.bin file size out of range";
        SN2MM_WARN("map: %s", error_.c_str());
        return false;
    }

    std::vector<uint8_t> raw(static_cast<size_t>(length));
    const size_t got = std::fread(raw.data(), 1, raw.size(), file);
    std::fclose(file);
    if (got != raw.size()) {
        error_ = "short read on sn2map.bin";
        SN2MM_WARN("map: %s", error_.c_str());
        return false;
    }

    if (!parse(raw, maxTexels)) {
        discardPixels();
        std::vector<MapPoint>().swap(points_);
        return false;
    }

    ready_ = true;
    SN2MM_INFO("map: %d mips (%d..%d), %d colours, %d markers",
               mipCount(),
               mipCount() > 0 ? mipSize(0) : 0,
               mipCount() > 0 ? mipSize(mipCount() - 1) : 0,
               paletteCount(),
               static_cast<int>(points_.size()));
    return true;
}

bool MapAsset::parse(const std::vector<uint8_t>& file, int maxTexels) {
    Cursor c{file.data(), file.size(), 0, true};

    const uint8_t* magic = c.bytes(4);
    if (magic == nullptr || std::memcmp(magic, kMagic, 4) != 0) {
        error_ = "sn2map.bin is not a packed map";
        SN2MM_WARN("map: %s", error_.c_str());
        return false;
    }

    const uint32_t version = c.u32();
    const uint32_t mipCount = c.u32();
    const uint32_t paletteCount = c.u32();
    if (!c.ok || version != kVersion) {
        error_ = "sn2map.bin has an unexpected version";
        SN2MM_WARN("map: %s (%u, expected %u)", error_.c_str(), version, kVersion);
        return false;
    }
    if (paletteCount == 0 || paletteCount > 256 || mipCount == 0 || mipCount > 16) {
        error_ = "sn2map.bin header out of range";
        SN2MM_WARN("map: %s (palette %u, mips %u)", error_.c_str(), paletteCount, mipCount);
        return false;
    }

    const uint8_t* palette = c.bytes(paletteCount * 3u);
    if (palette == nullptr) {
        error_ = "sn2map.bin palette truncated";
        SN2MM_WARN("map: %s", error_.c_str());
        return false;
    }
    palette_.assign(palette, palette + paletteCount * 3u);

    mips_.reserve(mipCount);
    uint32_t previousSize = 0;
    size_t decodedBytes = 0;
    for (uint32_t i = 0; i < mipCount; ++i) {
        const uint32_t size = c.u32();
        const uint32_t storedBytes = c.u32();
        const uint32_t rawBytes = c.u32();
        // The out-of-range check is here rather than after the read because a
        // corrupt size must not become a 4 GB allocation.
        if (!c.ok || size <= previousSize || size > 8192 || rawBytes != size * size ||
            storedBytes == 0 || storedBytes > rawBytes) {
            error_ = "sn2map.bin mip header is inconsistent";
            SN2MM_WARN("map: %s (mip %u, %ux%u, %u bytes)", error_.c_str(), i, size, size,
                       rawBytes);
            return false;
        }
        const uint8_t* stored = c.bytes(storedBytes);
        if (stored == nullptr) {
            error_ = "sn2map.bin mip truncated";
            SN2MM_WARN("map: %s (mip %u)", error_.c_str(), i);
            return false;
        }

        previousSize = size;
        if (static_cast<int>(size) > maxTexels) continue;
        // A valid header on each individual block cannot bound their sum.
        decodedBytes += rawBytes;
        if (decodedBytes > 32 * 1024 * 1024) {
            error_ = "sn2map.bin exceeds the decoded pixel budget";
            return false;
        }
        MapMip& mip = mips_.emplace_back();
        mip.size = static_cast<int>(size);
        mip.pixels.resize(rawBytes);
        if (storedBytes == rawBytes) {
            std::memcpy(mip.pixels.data(), stored, rawBytes);
        } else if (!decompress(stored, storedBytes, mip.pixels.data(), rawBytes)) {
            error_ = "sn2map.bin block did not decompress";
            SN2MM_WARN("map: %s (mip %u)", error_.c_str(), i);
            return false;
        }

        // Smaller palettes are valid too. A bad index must never reach the
        // upload loop, which reads three bytes per palette entry.
        if (paletteCount < 256 &&
            *std::max_element(mip.pixels.begin(), mip.pixels.end()) >= paletteCount) {
            error_ = "sn2map.bin palette index out of range";
            return false;
        }
    }
    if (mips_.empty()) {
        error_ = "sn2map.bin has no suitable resolution";
        return false;
    }

    const uint32_t markerCount = c.u32();
    const uint32_t markerStored = c.u32();
    const uint32_t markerRaw = c.u32();
    const uint8_t* markerBytes = c.bytes(markerStored);
    // Even an empty name needs 11 bytes for coordinates, category and length.
    if (!c.ok || markerBytes == nullptr || markerRaw > 8 * 1024 * 1024 ||
        markerCount > markerRaw / 11 || markerCount > 65536 || markerStored > markerRaw) {
        error_ = "sn2map.bin marker block truncated";
        SN2MM_WARN("map: %s", error_.c_str());
        return false;
    }

    std::vector<uint8_t> markerFlat;
    if (markerStored == markerRaw) {
        markerFlat.assign(markerBytes, markerBytes + markerStored);
    } else {
        markerFlat.resize(markerRaw);
        if (!decompress(markerBytes, markerStored, markerFlat.data(), markerRaw)) {
            error_ = "sn2map.bin marker block did not decompress";
            SN2MM_WARN("map: %s", error_.c_str());
            return false;
        }
    }

    points_.reserve(markerCount);
    Cursor m{markerFlat.data(), markerFlat.size(), 0, true};
    for (uint32_t i = 0; i < markerCount; ++i) {
        // encode_markers writes struct.pack('<iiBH', x, y, category, nameLen):
        // two int32, one byte, one uint16, and no padding, because struct's '<'
        // prefix turns alignment off. Reading the length as a u32 would swallow
        // the first two bytes of the name.
        const uint32_t x = m.u32();
        const uint32_t y = m.u32();
        const uint8_t* categoryByte = m.bytes(1);
        const uint8_t* lenBytes = m.bytes(2);
        if (!m.ok) {
            error_ = "sn2map.bin marker list truncated";
            SN2MM_WARN("map: %s (marker %u)", error_.c_str(), i);
            points_.clear();
            return false;
        }
        const uint8_t category = *categoryByte;
        const uint32_t nameLen = static_cast<uint32_t>(lenBytes[0]) |
                                 (static_cast<uint32_t>(lenBytes[1]) << 8);
        const uint8_t* nameBytes = m.bytes(nameLen);
        if (nameBytes == nullptr) {
            error_ = "sn2map.bin marker name truncated";
            SN2MM_WARN("map: %s (marker %u)", error_.c_str(), i);
            points_.clear();
            return false;
        }
        MapPoint point;
        point.xCm = static_cast<float>(static_cast<int32_t>(x));
        point.yCm = static_cast<float>(static_cast<int32_t>(y));
        point.category = category;
        point.name.assign(reinterpret_cast<const char*>(nameBytes), nameLen);
        points_.push_back(std::move(point));
    }

    return true;
}

bool MapAsset::decompress(const uint8_t* in, size_t inBytes, uint8_t* out, size_t outBytes) {
    DECOMPRESSOR_HANDLE handle = nullptr;
    if (!CreateDecompressor(COMPRESS_ALGORITHM_MSZIP, nullptr, &handle)) {
        SN2MM_ERROR("map: CreateDecompressor failed (%lu)", GetLastError());
        return false;
    }
    SIZE_T written = 0;
    const BOOL ok = Decompress(handle, const_cast<unsigned char*>(in), inBytes, out, outBytes,
                               &written);
    const DWORD err = ok ? 0 : GetLastError();
    CloseDecompressor(handle);
    if (!ok || written != outBytes) {
        SN2MM_ERROR("map: Decompress failed (%lu, %zu of %zu)", err, static_cast<size_t>(written),
                    outBytes);
        return false;
    }
    return true;
}

uint32_t MapAsset::paletteColour(int index) const {
    if (index < 0 || index >= paletteCount()) {
        return 0xFFFF00FFu;  // magenta: a broken sample should be visible
    }
    // RGB triples become ImGui's packed 0xAABBGGRR colour.
    const uint8_t* rgb = palette_.data() + index * 3;
    return 0xFF000000u | (static_cast<uint32_t>(rgb[2]) << 16) |
           (static_cast<uint32_t>(rgb[1]) << 8) | static_cast<uint32_t>(rgb[0]);
}

const uint8_t* MapAsset::mipPixels(int index) const {
    if (index < 0 || index >= static_cast<int>(mips_.size())) {
        return nullptr;
    }
    return mips_[index].pixels.data();
}

int MapAsset::mipSize(int index) const {
    if (index < 0 || index >= mipCount()) return 0;
    return mips_[static_cast<size_t>(index)].size;
}

double MapAsset::cmPerTexel(int index) const {
    const int size = mipSize(index);
    return size > 0 ? kMapExtentCm / size : 0.0;
}

int MapAsset::mipForMetresPerPixel(double metresPerPixel) const {
    if (mips_.empty()) return 0;
    if (!(metresPerPixel > 0.0)) return mipCount() - 1;

    // Metres on screen, centimetres on the grid. The target is one texel per
    // screen *block*, not per pixel: the draw path emits a rectangle per run of
    // equal colour, so a pixel-fine grid would mean a rectangle per pixel. Eight
    // pixels is the block terrain_draw already uses, and the rungs were baked
    // around it.
    return mipForBlockSize(metresPerPixel, 8.0);
}

int MapAsset::mipForBlockSize(double metresPerPixel, double blockPx) const {
    if (mips_.empty()) return 0;
    if (!(metresPerPixel > 0.0)) return mipCount() - 1;
    if (!(blockPx > 0.0)) blockPx = 8.0;

    // A coarser block samples a wider patch of world per sample, so it wants a
    // coarser rung: the target grid is "the rung whose texel is about one block
    // wide". The fullscreen map passes its own block size here so the two stay
    // in step; at 8 px this is exactly the old rule.
    const double targetGrid = kMapExtentCm / (metresPerPixel * 100.0 * blockPx);
    for (size_t i = 0; i < mips_.size(); ++i) {
        if (static_cast<double>(mips_[i].size) >= targetGrid) return static_cast<int>(i);
    }
    return mipCount() - 1;
}

int MapAsset::sample(double xCm, double yCm, int mip) const {
    if (mip < 0 || mip >= mipCount()) return -1;
    const MapMip& rung = mips_[static_cast<size_t>(mip)];
    if (rung.size <= 0) return -1;

    // Row 0 of the grid is the top of the image, and the image's top is the
    // world's largest Y - which is the *south* end, because north is -Y. This is
    // the wiki raster's own layout, verified against the markers' own lat/long in
    // tools/wikimap/markers.json (corr(pixelY, mercatorY) = -1.0000 over 8135
    // points), so the sampler is not mirrored. Everything that *draws* the map has to match this
    // row order, not the other way round; ui/mapprojection.h is where that sign
    // lives, and it is the one that was wrong.
    //
    // The grid covers [minX, maxX) across and (minY, maxY] down; the bottom row's
    // span reaches minY, so a point exactly on the south edge belongs to the last
    // row rather than to nothing. The north-east corner is the half-open end, and
    // a point exactly there is outside - which is the same convention the wiki
    // raster itself uses, one pixel wide.
    const double cellCm = kMapExtentCm / rung.size;
    const double fx = (xCm - kMapMinX) / cellCm;
    const double fy = (kMapMaxY - yCm) / cellCm;
    if (fx < 0.0 || fy < 0.0) return -1;

    const int i = static_cast<int>(fx);
    if (i >= rung.size) return -1;
    // The south edge (y == minY) is the one point that maps to row `size`; it
    // belongs to the last row. Anything further south is genuinely off the map and
    // the > comparison is what keeps the two apart.
    if (fy > static_cast<double>(rung.size)) return -1;
    const int j = std::min(static_cast<int>(fy), rung.size - 1);
    return rung.pixels[static_cast<size_t>(j) * static_cast<size_t>(rung.size) +
                       static_cast<size_t>(i)];
}

size_t MapAsset::pixelBytes() const {
    size_t bytes = 0;
    for (const auto& mip : mips_) bytes += mip.pixels.capacity();
    return bytes;
}

void MapAsset::discardPixels() {
    std::vector<MapMip>().swap(mips_);
    std::vector<uint8_t>().swap(palette_);
}

}  // namespace sn2mm
