#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

#include "render/mapasset.h"

namespace sn2mm {

enum class BasemapStage { Idle, Preparing, Prepared, Uploading, Textured, Rectangles, Unavailable };

// Draw reads one snapshot. An asset is exposed only in a terminal state, after
// the game thread has decided whether to retain or discard the CPU pixels.
struct BasemapSnapshot {
    BasemapStage stage = BasemapStage::Idle;
    const MapAsset* asset = nullptr;
    std::uint64_t texture = 0;
    int texels = 0;
};

// Session lifetime. The render callback requests once. A Windows pool worker
// owns asset_ and bgra_ until Prepared. The game thread makes the one engine
// call and publishes an immutable view. Drawing never waits for the worker.
class BasemapResources {
public:
    using Upload = std::uint64_t (*)(const std::uint8_t*, int);

    void request(int maxTexels, const wchar_t* path = nullptr);
    void tick(Upload upload);
    BasemapSnapshot view() const;

private:
    static void CALLBACK prepare(PTP_CALLBACK_INSTANCE instance, void* context);
    void decode();

    std::atomic<BasemapStage> stage_{BasemapStage::Idle};
    HMODULE module_ = nullptr;
    std::wstring path_;
    int maxTexels_ = 0;
    MapAsset asset_;
    std::unique_ptr<std::uint8_t[]> bgra_;
    std::uint64_t texture_ = 0;
    int texels_ = 0;
};

BasemapResources& basemapResources();

}  // namespace sn2mm
