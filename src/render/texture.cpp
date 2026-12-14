// texture.cpp - uploading the baked map as a game texture, once.
//
// See texture.h for why this exists. The mechanics, in the order they matter:
//
//   * CreateTransient is a UObject factory, so it runs on the game thread. The
//     world tick callback is that thread; the draw callback is not.
//   * The pixel format is BGRA8, which is EPixelFormat 2 in this build. The
//     format table the function indexes (RVA 0x0D662C90, 0x30 bytes per
//     entry) has blockSize 1 / blockDim 1 there, so any width and height
//     pass its divisibility check - a compressed format would not.
//   * RegisterTexture takes the UTexture* and returns a handle whose second
//     field is the integer the renderer resolves. That integer, not the
//     texture pointer, is what ImDrawList::AddImage has to carry.
//
// Everything here is best effort. If any step fails the id stays zero and the
// fullscreen map keeps drawing rectangles, which is exactly how it worked
// before this file existed.

#include "render/texture.h"

#include <windows.h>

#include <vector>

#include "offsets.h"
#include "render/mapasset.h"
#include "util/log.h"
#include "util/symbols.h"

namespace sn2mm {
namespace {

// The rung to upload. 4096 is the finest the asset carries: 0.8 m per texel
// over the 3276.8 m map, 67 MB once expanded to BGRA. The old choice was 2048
// (16.7 MB, 1.6 m per texel), which looked flat next to the wiki map because
// the panel can zoom to 0.2 m per pixel -- one texel then covers eight screen
// pixels. The upload is a one-off CreateTransient on first draw, so the cost
// is a single stall at startup rather than per-frame bandwidth.
constexpr int kUploadMip = 5;  // 4096 x 4096

// BGRA8. Confirmed from the format table the factory indexes.
constexpr int kPixelFormatBGRA8 = 2;

// FName is 8 bytes and is passed by reference, because it is a class type with
// a user-provided constructor. Built once here rather than per attempt.
constexpr const char* kTextureName = "SN2MinimapBasemap";

using FnFNameCtor = void (*)(void* self, const char* name);
// FName is 8 bytes with a trivial copy constructor, so MSVC passes it by value in
// the register - not by reference. Passing a pointer here puts a stack address
// into UTexture2D::Name, and the crash lands much later, in GetPathName, when the
// engine walks the name table with that address as an index.
using FnCreateTransient = void* (*)(int width, int height, unsigned char format,
                                    unsigned long long name, const void* dataView);
// Unlike CreateTransient, this one really does take the FName by reference:
// its first instruction after the prologue is `mov (%rbx),%rax` on the r8
// argument, dereferencing it to read the eight-byte name. Passing the value
// here would dereference the name itself. The sret pointer lands in rdx, which
// is why the first parameter after `self` is the out handle.
using FnRegisterTexture = void* (*)(void* self, void* outHandle, const void* name,
                                    void* texture, bool isValid);

// Blocks until the render thread has drained. Used once, between creating the
// texture and first drawing it.
using FnFlushRenderingCommands = void (*)();

// Marks the object as GC-rooted. Without this the UTexture we build is an
// object with no references anywhere: the module texture table stores a bare
// UTexture* and nothing else points at it, so the next GC frees it and the
// table entry becomes a dangling pointer. That is not a theoretical risk -
// it crashed the game in FTextureManager::FTextureEntry::GetResourceHandle
// a few minutes into the first run. EInternalObjectFlags::RootSet is 1 << 30
// (confirmed from the mask IsSafeForRootSet tests against).
using FnSetInternalFlags = void (*)(const void* self, int flags);
constexpr int kInternalFlagRootSet = 1 << 30;

// The 16 bytes CreateTransient's last argument points at: a pointer and a
// length. TArrayView is exactly that and nothing else.
struct DataView {
    const unsigned char* data = nullptr;
    long long count = 0;
};

// A FImGuiTextureHandle: the name it was registered under, then the id.
struct TextureHandle {
    unsigned long long name = 0;
    long long id = -1;
};

}  // namespace

void MapTexture::ensure() {
    if (attempted_) {
        return;
    }
    attempted_ = true;

    const MapAsset& map = mapAsset();
    if (!map.ready()) {
        error_ = "no map asset";
        SN2MM_WARN("basemap texture: %s; keeping rectangles", error_.c_str());
        return;
    }
    if (kUploadMip >= map.mipCount()) {
        error_ = "asset has too few mips";
        SN2MM_WARN("basemap texture: %s; keeping rectangles", error_.c_str());
        return;
    }

    const int texels = map.mipSize(kUploadMip);
    const unsigned char* indices = map.mipPixels(kUploadMip);
    const unsigned char* palette = map.paletteTriples();
    if (texels <= 0 || indices == nullptr || palette == nullptr) {
        error_ = "asset has no pixel data";
        SN2MM_WARN("basemap texture: %s; keeping rectangles", error_.c_str());
        return;
    }

    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if (base == 0) {
        error_ = "no module base";
        return;
    }
    auto nameCtor = reinterpret_cast<FnFNameCtor>(
        symbolAddress(base, rva::RVA_FName_Construct, nullptr));
    auto createTransient = reinterpret_cast<FnCreateTransient>(
        symbolAddress(base, rva::RVA_UTexture2D_CreateTransient, nullptr));
    auto registerTexture = reinterpret_cast<FnRegisterTexture>(
        symbolAddress(base, rva::RVA_FImGuiModule_RegisterTexture, nullptr));
    auto setInternalFlags = reinterpret_cast<FnSetInternalFlags>(
        symbolAddress(base, rva::RVA_UObjectBaseUtility_SetInternalFlags, nullptr));
    if (nameCtor == nullptr || createTransient == nullptr || registerTexture == nullptr) {
        error_ = "texture symbols missing";
        SN2MM_WARN("basemap texture: %s; keeping rectangles", error_.c_str());
        return;
    }

    // Expand the palette. The asset stores R,G,B triples and the texture is
    // declared BGRA8, so byte 0 is read by the GPU as blue: the red and blue
    // bytes have to swap here or the map is painted with its channels exchanged.
    //
    // This was wrong for months and nothing caught it, because a swapped map is
    // still a plausible map - it just is not this one. The wiki's sand came out
    // pale blue and its ocean came out brown. Measured on a 2464x1504 panel
    // screenshot, sampling 2485 pixels at the player's own view scale against
    // tools/wikimap/simple.webp: mean absolute channel error 32.80 as R,G,B and
    // 10.66 as B,G,R. paletteColour() below always had this right - it packs
    // 0xAABBGGRR by hand - so only the texture path was affected.
    const size_t pixels = static_cast<size_t>(texels) * static_cast<size_t>(texels);
    std::vector<unsigned char> bgra(pixels * 4);
    for (size_t i = 0; i < pixels; ++i) {
        const unsigned char* rgb = palette + static_cast<size_t>(indices[i]) * 3;
        unsigned char* out = bgra.data() + i * 4;
        out[0] = rgb[2];
        out[1] = rgb[1];
        out[2] = rgb[0];
        out[3] = 255;
    }

    // CreateTransient builds the UObject, but its GPU resource is only
    // created on the render thread. Registering it immediately and then
    // drawing it in the same frame resolves to an entry whose texture has
    // no resource yet, and the renderer falls back to its default white
    // texture - which is exactly the flat panel the first runs drew.
    // Flushing forces the resource into existence before the id is used.
    if (auto flush = reinterpret_cast<FnFlushRenderingCommands>(
            symbolAddress(base, rva::RVA_FlushRenderingCommands, nullptr))) {
        flush();
    }
    unsigned long long fname = 0;
    nameCtor(&fname, kTextureName);

    DataView view{bgra.data(), static_cast<long long>(bgra.size())};
    void* texture = createTransient(texels, texels, kPixelFormatBGRA8, fname, &view);
    if (texture == nullptr) {
        error_ = "CreateTransient returned null";
        SN2MM_WARN("basemap texture: %s; keeping rectangles", error_.c_str());
        return;
    }

    // Root it before anything else can run: the object exists only as a raw
    // pointer from here on, and nothing in the engine references it.
    if (setInternalFlags != nullptr) {
        setInternalFlags(texture, kInternalFlagRootSet);
    } else {
        SN2MM_WARN("basemap texture: no SetInternalFlags; the texture may be collected");
    }

    // The module ignores its `this` and works off its own singleton, which is
    // why a null here is harmless - see the disassembly note in texture.h.
    TextureHandle handle;
    registerTexture(nullptr, &handle, &fname, texture, false);
    if (handle.id < 0) {
        error_ = "RegisterTexture gave no id";
        SN2MM_WARN("basemap texture: %s; keeping rectangles", error_.c_str());
        return;
    }

    // What AddImage has to carry is the handle's index, not the UTexture*.
    // The renderer resolves an ImTextureID through the module's texture table
    // (ReleaseTexture scales the id by 0xD0, the entry stride), so a raw
    // UTexture* lands far outside the table and samples as missing-texture
    // magenta - which is exactly what the first run drew.
    id_ = static_cast<std::uint64_t>(handle.id);
    texels_ = texels;
    SN2MM_INFO("basemap texture: %dx%d uploaded as id %llu (%.1f m per texel)",
               texels, texels, static_cast<unsigned long long>(id_),
               map.cmPerTexel(kUploadMip) / 100.0);
}

MapTexture& mapTexture() {
    static MapTexture instance;
    return instance;
}

}  // namespace sn2mm