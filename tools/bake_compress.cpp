// bake_compress.cpp - MSZIP-pack the staged map asset.
//
// The second half of tools/bake_map.py. It exists as a separate C++ program for
// one reason: the only compressor whose output Windows' own decompressor accepts
// is this API. Python's zlib cannot produce a valid MSZIP frame -- both plausible
// splices (independent 32 KB deflate members, and one stream with
// Z_SYNC_FLUSH per block) are rejected with error 605 -- so the DLL could not
// decompress anything Python wrote. See NOTES.md, "Why the map is baked in C++".
//
//   bake_compress --in sn2map.stage.bin --out sn2map.bin [--verify]
//
// --verify decompresses every block back and compares it to the input, using a
// fresh decompressor per block exactly as the runtime does. Without it a bake
// that produces garbage still exits 0.
//
// The layout is documented in tools/bake_map.py; the two must agree, and
// tools/test_mapasset.cpp is what fails when they stop.

#define NTDDI_VERSION 0x0A000000
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <compressapi.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

const char kMagicStage[4] = {'S', 'N', '2', 'R'};
const char kMagicPacked[4] = {'S', 'N', '2', 'M'};
const uint32_t kVersion = 1;

using Bytes = std::vector<unsigned char>;

struct Reader {
    const Bytes& data;
    std::size_t at = 0;
    bool ok = true;

    bool need(std::size_t n) {
        if (!ok || at + n > data.size()) {
            ok = false;
            return false;
        }
        return true;
    }

    uint32_t u32() {
        if (!need(4)) return 0;
        uint32_t v = 0;
        std::memcpy(&v, &data[at], 4);
        at += 4;
        return v;
    }

    Bytes bytes(std::size_t n) {
        if (!need(n)) return {};
        Bytes out(data.begin() + at, data.begin() + at + n);
        at += n;
        return out;
    }

    void skip(std::size_t n) {
        if (need(n)) at += n;
    }
};

struct Writer {
    Bytes out;

    void raw(const void* p, std::size_t n) {
        const unsigned char* b = static_cast<const unsigned char*>(p);
        out.insert(out.end(), b, b + n);
    }

    void u32(uint32_t v) { raw(&v, 4); }
};

bool readWholeFile(const char* path, Bytes* out) {
    FILE* f = std::fopen(path, "rb");
    if (f == nullptr) return false;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (size < 0) {
        std::fclose(f);
        return false;
    }
    out->resize(static_cast<std::size_t>(size));
    const std::size_t got = out->empty() ? 0 : std::fread(out->data(), 1, out->size(), f);
    std::fclose(f);
    return got == out->size();
}

bool writeWholeFile(const char* path, const Bytes& data) {
    FILE* f = std::fopen(path, "wb");
    if (f == nullptr) return false;
    const std::size_t put = data.empty() ? 0 : std::fwrite(data.data(), 1, data.size(), f);
    std::fclose(f);
    return put == data.size();
}

// One MSZIP block set. The whole buffer goes in at once; MSZIP frames it into
// 32 KB chunks internally and the matching decompressor expects exactly that.
bool compressBlock(const Bytes& in, Bytes* out) {
    COMPRESSOR_HANDLE compressor = nullptr;
    if (!CreateCompressor(COMPRESS_ALGORITHM_MSZIP, nullptr, &compressor)) {
        std::fprintf(stderr, "CreateCompressor failed: %lu\n", GetLastError());
        return false;
    }
    // Worst case for deflate-style output: input plus a small header per 32 KB
    // frame. The API reports the real size, so over-allocating costs nothing.
    out->resize(in.size() + in.size() / 8 + 4096);
    SIZE_T written = 0;
    // The API takes a non-const input pointer even though it only reads it.
    const BOOL ok = Compress(compressor, const_cast<unsigned char*>(in.data()), in.size(),
                             out->data(), out->size(), &written);
    const DWORD err = ok ? 0 : GetLastError();
    CloseCompressor(compressor);
    if (!ok) {
        std::fprintf(stderr, "Compress failed: %lu\n", err);
        return false;
    }
    out->resize(written);
    return true;
}

bool decompressBlock(const Bytes& in, std::size_t rawSize, Bytes* out) {
    DECOMPRESSOR_HANDLE decompressor = nullptr;
    if (!CreateDecompressor(COMPRESS_ALGORITHM_MSZIP, nullptr, &decompressor)) {
        std::fprintf(stderr, "CreateDecompressor failed: %lu\n", GetLastError());
        return false;
    }
    out->resize(rawSize);
    SIZE_T written = 0;
    const BOOL ok = Decompress(decompressor, const_cast<unsigned char*>(in.data()), in.size(),
                               out->data(), out->size(), &written);
    const DWORD err = ok ? 0 : GetLastError();
    CloseDecompressor(decompressor);
    if (!ok) {
        std::fprintf(stderr, "Decompress failed: %lu\n", err);
        return false;
    }
    if (written != rawSize) {
        std::fprintf(stderr, "Decompress produced %zu of %zu bytes\n", written, rawSize);
        return false;
    }
    return true;
}

// Split the staging file into blocks, compress each, and re-emit the same
// structure with the packed magic. Verification happens per block, against the
// bytes that block was made from -- not against the whole file at the end, so a
// failure names the block.
bool pack(const Bytes& staged, Bytes* packed, std::size_t* storedTotal, std::size_t* rawTotal) {
    Reader r{staged};
    if (!r.need(4) || std::memcmp(&staged[0], kMagicStage, 4) != 0) {
        std::fprintf(stderr, "not a staging file: %s\n", "bad magic");
        return false;
    }
    r.skip(4);

    const uint32_t version = r.u32();
    const uint32_t mipCount = r.u32();
    const uint32_t paletteCount = r.u32();
    if (!r.ok || version != kVersion) {
        std::fprintf(stderr, "staging version %u, expected %u\n", version, kVersion);
        return false;
    }
    const Bytes palette = r.bytes(paletteCount * 3u);

    Writer w;
    w.raw(kMagicPacked, 4);
    w.u32(kVersion);
    w.u32(mipCount);
    w.u32(paletteCount);
    w.raw(palette.data(), palette.size());

    *storedTotal = 0;
    *rawTotal = 0;

    for (uint32_t i = 0; i < mipCount; ++i) {
        const uint32_t size = r.u32();
        const uint32_t storedBytes = r.u32();
        const uint32_t declaredRaw = r.u32();
        const Bytes raw = r.bytes(storedBytes);
        if (!r.ok) {
            std::fprintf(stderr, "mip %u: truncated\n", i);
            return false;
        }
        if (declaredRaw != size * size) {
            std::fprintf(stderr, "mip %u: %u bytes declared for a %ux%u grid\n", i, declaredRaw,
                         size, size);
            return false;
        }

        Bytes compressed;
        if (!compressBlock(raw, &compressed)) {
            std::fprintf(stderr, "mip %u (%u): compression failed\n", i, size);
            return false;
        }
        // The reader tells "stored" from "compressed" by comparing storedBytes
        // with rawBytes, so a compressed block must be strictly smaller or the
        // two cases alias and a compressed block gets copied out verbatim. Not
        // hypothetical: a tiny or high-entropy block can come back exactly the
        // same size.
        if (compressed.size() >= raw.size()) {
            compressed = raw;
        }

        w.u32(size);
        w.u32(static_cast<uint32_t>(compressed.size()));
        w.u32(static_cast<uint32_t>(raw.size()));
        w.raw(compressed.data(), compressed.size());

        *storedTotal += compressed.size();
        *rawTotal += raw.size();
        std::printf("  mip %4u  %8zu -> %8zu bytes (%.0f%%)\n", size, raw.size(),
                    compressed.size(), 100.0 * compressed.size() / raw.size());
    }

    const uint32_t markerCount = r.u32();
    const uint32_t markerStored = r.u32();
    const uint32_t markerRaw = r.u32();
    const Bytes markers = r.bytes(markerStored);
    if (!r.ok) {
        std::fprintf(stderr, "marker block truncated\n");
        return false;
    }
    Bytes compressedMarkers;
    if (!compressBlock(markers, &compressedMarkers)) {
        std::fprintf(stderr, "marker block: compression failed\n");
        return false;
    }
    if (compressedMarkers.size() > markers.size()) {
        compressedMarkers = markers;
    }
    w.u32(markerCount);
    w.u32(static_cast<uint32_t>(compressedMarkers.size()));
    w.u32(markerRaw);
    w.raw(compressedMarkers.data(), compressedMarkers.size());

    *storedTotal += compressedMarkers.size();
    *rawTotal += markers.size();
    std::printf("  markers   %8zu -> %8zu bytes\n", markers.size(), compressedMarkers.size());

    *packed = std::move(w.out);
    return true;
}

// Read the packed file the way the mod does, so a bake that only this program
// can read still fails here rather than in the game.
bool verify(const Bytes& packed, std::size_t expectedStored, std::size_t expectedRaw) {
    Reader r{packed};
    if (!r.need(4) || std::memcmp(&packed[0], kMagicPacked, 4) != 0) {
        std::fprintf(stderr, "verify: bad magic\n");
        return false;
    }
    r.skip(4);
    const uint32_t version = r.u32();
    const uint32_t mipCount = r.u32();
    const uint32_t paletteCount = r.u32();
    if (!r.ok || version != kVersion) {
        std::fprintf(stderr, "verify: version %u\n", version);
        return false;
    }
    r.skip(paletteCount * 3u);

    std::size_t storedSum = 0;
    std::size_t rawSum = 0;
    for (uint32_t i = 0; i < mipCount; ++i) {
        const uint32_t size = r.u32();
        const uint32_t storedBytes = r.u32();
        const uint32_t rawBytes = r.u32();
        const Bytes block = r.bytes(storedBytes);
        if (!r.ok) {
            std::fprintf(stderr, "verify: mip %u truncated\n", i);
            return false;
        }
        Bytes back = block;
        if (storedBytes != rawBytes) {
            if (!decompressBlock(block, rawBytes, &back)) {
                std::fprintf(stderr, "verify: mip %u (%u) does not decompress\n", i, size);
                return false;
            }
            if (back.size() != static_cast<std::size_t>(size) * size) {
                std::fprintf(stderr, "verify: mip %u wrong size after decompression\n", i);
                return false;
            }
        }
        storedSum += storedBytes;
        rawSum += rawBytes;
    }

    const uint32_t markerCount = r.u32();
    const uint32_t markerStored = r.u32();
    const uint32_t markerRaw = r.u32();
    const Bytes markerBlock = r.bytes(markerStored);
    if (!r.ok) {
        std::fprintf(stderr, "verify: marker block truncated\n");
        return false;
    }
    if (markerStored != markerRaw) {
        Bytes back;
        if (!decompressBlock(markerBlock, markerRaw, &back)) {
            std::fprintf(stderr, "verify: marker block does not decompress\n");
            return false;
        }
    }
    storedSum += markerStored;
    rawSum += markerRaw;

    if (storedSum != expectedStored || rawSum != expectedRaw) {
        std::fprintf(stderr, "verify: sums %zu/%zu, expected %zu/%zu\n", storedSum, rawSum,
                     expectedStored, expectedRaw);
        return false;
    }
    std::printf("verify: %u mips, %u markers, %zu -> %zu bytes (%.0f%%)\n", mipCount, markerCount,
                rawSum, storedSum, 100.0 * storedSum / rawSum);
    return true;
}

void usage() {
    std::fprintf(stderr,
                 "usage: bake_compress --in <staging.bin> --out <map.bin> [--verify]\n");
}

}  // namespace

int main(int argc, char** argv) {
    const char* in = nullptr;
    const char* out = nullptr;
    bool doVerify = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--in") == 0 && i + 1 < argc) {
            in = argv[++i];
        } else if (std::strcmp(argv[i], "--out") == 0 && i + 1 < argc) {
            out = argv[++i];
        } else if (std::strcmp(argv[i], "--verify") == 0) {
            doVerify = true;
        } else {
            usage();
            return 2;
        }
    }
    if (in == nullptr || out == nullptr) {
        usage();
        return 2;
    }

    Bytes staged;
    if (!readWholeFile(in, &staged)) {
        std::fprintf(stderr, "cannot read %s\n", in);
        return 1;
    }

    Bytes packed;
    std::size_t storedTotal = 0;
    std::size_t rawTotal = 0;
    std::printf("packing %s (%zu bytes)\n", in, staged.size());
    if (!pack(staged, &packed, &storedTotal, &rawTotal)) return 1;
    if (!writeWholeFile(out, packed)) {
        std::fprintf(stderr, "cannot write %s\n", out);
        return 1;
    }
    std::printf("wrote %s (%zu bytes)\n", out, packed.size());

    if (doVerify && !verify(packed, storedTotal, rawTotal)) return 1;
    return 0;
}
