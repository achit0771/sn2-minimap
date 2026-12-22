#include "render/basemap_resources.h"

#include <array>
#include <chrono>
#include <cstring>
#include <new>

#include "render/basemap_size.h"
#include "util/log.h"

namespace sn2mm {
namespace {

using Clock = std::chrono::steady_clock;

double elapsedMs(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

}  // namespace

BasemapResources& basemapResources() {
    static BasemapResources resources;
    return resources;
}

void BasemapResources::request(int maxTexels, const wchar_t* path) {
    auto idle = BasemapStage::Idle;
    if (!stage_.compare_exchange_strong(idle, BasemapStage::Preparing)) return;

    maxTexels_ = isBasemapTextureSize(maxTexels) ? maxTexels : kDefaultBasemapTexels;
    if (path) path_ = path;
    SN2MM_INFO("basemap: first open, preparing up to %d px", maxTexels_);

    // Keep this DLL mapped until the worker has returned, including when
    // the player closes the game immediately after opening the map.
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                            reinterpret_cast<LPCWSTR>(&prepare), &module_) ||
        !TrySubmitThreadpoolCallback(&prepare, this, nullptr)) {
        const auto code = GetLastError();
        if (module_) FreeLibrary(module_);
        SN2MM_WARN("basemap: could not queue preparation (%lu)", code);
        stage_.store(BasemapStage::Unavailable, std::memory_order_release);
    }
}

void CALLBACK BasemapResources::prepare(PTP_CALLBACK_INSTANCE instance, void* context) {
    auto& self = *static_cast<BasemapResources*>(context);
    FreeLibraryWhenCallbackReturns(instance, self.module_);
    try {
        self.decode();
    } catch (...) {
        self.bgra_.reset();
        self.asset_ = MapAsset{};
        SN2MM_WARN("basemap: preparation failed");
        self.stage_.store(BasemapStage::Unavailable, std::memory_order_release);
    }
}

void BasemapResources::decode() {
    const auto start = Clock::now();
    const bool loaded = path_.empty() ? asset_.init(maxTexels_)
                                      : asset_.initAt(path_.c_str(), maxTexels_);
    if (!loaded) {
        SN2MM_WARN("basemap: unavailable (%s)", asset_.error());
        stage_.store(BasemapStage::Unavailable, std::memory_order_release);
        return;
    }

    const int level = asset_.mipCount() - 1;
    texels_ = asset_.mipSize(level);
    const size_t count = static_cast<size_t>(texels_) * texels_;
    bgra_.reset(new (std::nothrow) std::uint8_t[count * 4]);
    if (bgra_) {
        // Build the palette once. The asset stores RGB, the engine wants BGRA8.
        std::array<std::array<std::uint8_t, 4>, 256> colours{};
        for (int i = 0; i < asset_.paletteCount(); ++i) {
            const auto* rgb = asset_.paletteTriples() + 3 * i;
            colours[i] = {rgb[2], rgb[1], rgb[0], 255};
        }
        const auto* indices = asset_.mipPixels(level);
        for (size_t i = 0; i < count; ++i) {
            std::memcpy(bgra_.get() + 4 * i, colours[indices[i]].data(), 4);
        }
    }
    SN2MM_INFO("basemap: prepared in %.2f ms, mip bytes=%zu, staging bytes=%zu",
               elapsedMs(start), asset_.pixelBytes(), bgra_ ? count * 4 : 0);
    stage_.store(BasemapStage::Prepared, std::memory_order_release);
}

void BasemapResources::tick(Upload upload) {
    if (stage_.load(std::memory_order_acquire) != BasemapStage::Prepared) return;
    auto expected = BasemapStage::Prepared;
    if (!stage_.compare_exchange_strong(expected, BasemapStage::Uploading)) return;

    const auto start = Clock::now();
    if (bgra_ && upload) texture_ = upload(bgra_.get(), texels_);
    bgra_.reset();
    if (texture_) asset_.discardPixels();
    SN2MM_INFO("basemap: %s %d px, id=%llu, game thread %.2f ms, retained mip bytes=%zu, "
               "staging bytes=0, wiki points=%zu",
               texture_ ? "textured" : "rectangles", texels_,
               static_cast<unsigned long long>(texture_), elapsedMs(start),
               asset_.pixelBytes(), asset_.points().size());
    stage_.store(texture_ ? BasemapStage::Textured : BasemapStage::Rectangles,
                 std::memory_order_release);
}

BasemapSnapshot BasemapResources::view() const {
    const auto state = stage_.load(std::memory_order_acquire);
    if (state == BasemapStage::Textured || state == BasemapStage::Rectangles) {
        return {state, &asset_, texture_, texels_};
    }
    return {state};
}

}  // namespace sn2mm
