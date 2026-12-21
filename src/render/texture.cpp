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

#include "offsets.h"
#include "util/log.h"
#include "util/symbols.h"

namespace sn2mm {
namespace {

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

std::uint64_t uploadBasemap(const std::uint8_t* bgra, int texels) {
    if (!bgra || texels <= 0) return 0;
    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if (base == 0) return 0;
    auto nameCtor = reinterpret_cast<FnFNameCtor>(
        symbolAddress(base, rva::RVA_FName_Construct, nullptr));
    auto createTransient = reinterpret_cast<FnCreateTransient>(
        symbolAddress(base, rva::RVA_UTexture2D_CreateTransient, nullptr));
    auto registerTexture = reinterpret_cast<FnRegisterTexture>(
        symbolAddress(base, rva::RVA_FImGuiModule_RegisterTexture, nullptr));
    auto setInternalFlags = reinterpret_cast<FnSetInternalFlags>(
        symbolAddress(base, rva::RVA_UObjectBaseUtility_SetInternalFlags, nullptr));
    if (!nameCtor || !createTransient || !registerTexture || !setInternalFlags) {
        SN2MM_WARN("basemap texture: texture or GC protection unavailable");
        return 0;
    }

    unsigned long long fname = 0;
    nameCtor(&fname, kTextureName);

    DataView view{bgra, 4LL * texels * texels};
    void* texture = createTransient(texels, texels, kPixelFormatBGRA8, fname, &view);
    if (!texture) {
        SN2MM_WARN("basemap texture: CreateTransient failed");
        return 0;
    }

    // Drain pending render commands before publishing the handle. Creation and
    // registration both run within this world tick, before the next engine GC.
    if (auto flush = reinterpret_cast<FnFlushRenderingCommands>(
            symbolAddress(base, rva::RVA_FlushRenderingCommands, nullptr))) {
        flush();
    }

    // This engine build uses the module singleton internally.
    TextureHandle handle;
    registerTexture(nullptr, &handle, &fname, texture, false);
    if (handle.id <= 0) {
        SN2MM_WARN("basemap texture: RegisterTexture gave no usable id");
        return 0;
    }
    // Retain only a successfully registered texture. A failed registration
    // leaves no external reference and the engine can collect the object.
    setInternalFlags(texture, kInternalFlagRootSet);
    return static_cast<std::uint64_t>(handle.id);
}

}  // namespace sn2mm