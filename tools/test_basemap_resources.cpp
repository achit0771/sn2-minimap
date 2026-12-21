// Exercise the real worker, publication boundary and failure paths without UE.
#include "render/basemap_resources.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

namespace {

using namespace sn2mm;
int calls = 0;
int requested = 0;
bool succeed = true;
DWORD owner = 0;
const MapAsset* reference = nullptr;

void check(bool ok, const char* message) {
    if (ok) return;
    std::fprintf(stderr, "FAIL %s\n", message);
    std::exit(1);
}

std::uint64_t fakeUpload(const std::uint8_t* bytes, int size) {
    ++calls;
    check(GetCurrentThreadId() == owner, "only tick may upload");
    check(size == requested && bytes, "selected resolution");
    int level = 0;
    while (level < reference->mipCount() && reference->mipSize(level) != size) ++level;
    const auto* pixels = reference->mipPixels(level);
    check(pixels != nullptr, "matching reference level");
    for (int i = 0; i < size * size; i += 7919) {
        const auto colour = reference->paletteColour(pixels[i]);
        const auto* p = bytes + 4 * i;
        check(p[0] == ((colour >> 16) & 255) && p[1] == ((colour >> 8) & 255) &&
              p[2] == (colour & 255) && p[3] == 255, "BGRA palette conversion");
    }
    return succeed ? 33 : 0;
}

void exercise(const wchar_t* file, int resolution, BasemapStage expected) {
    BasemapResources resources;
    requested = resolution;
    succeed = expected == BasemapStage::Textured;
    calls = 0;
    for (int i = 0; i < 100; ++i) resources.tick(fakeUpload);
    check(resources.view().stage == BasemapStage::Idle && !resources.view().asset && !calls,
          "minimap only stays idle");

    const auto start = std::chrono::steady_clock::now();
    resources.request(resolution, file);
    // Rapid reopens cannot replace a pending job or change its resolution.
    for (int i = 0; i < 100; ++i) resources.request(1024, L"missing-again.bin");
    while (resources.view().stage == BasemapStage::Preparing) {
        check(!resources.view().asset, "decoder never exposes a partial map");
        check(std::chrono::steady_clock::now() - start < std::chrono::seconds(10), "worker timeout");
        Sleep(1);
    }
    check(!resources.view().asset && calls == 0, "no publication before tick");
    resources.tick(fakeUpload);
    const auto first = resources.view();
    check(first.stage == expected, "terminal state");
    for (int i = 0; i < 100; ++i) {
        resources.request(4096, file);
        resources.tick(fakeUpload);
        const auto again = resources.view();
        check(again.asset == first.asset && again.texture == first.texture &&
              again.stage == expected, "reopens keep the original result");
    }
    if (expected == BasemapStage::Unavailable) {
        check(!calls && !first.asset && !first.texture, "failed asset never uploaded");
        return;
    }
    check(calls == 1 && first.asset && first.texels == resolution, "single upload");
    const auto& map = *first.asset;
    check(map.points().size() == reference->points().size(), "Wiki layer preserved");
    if (succeed) {
        check(first.texture == 33 && map.pixelBytes() == 0 && map.mipCount() == 0 &&
              map.sample(kMapMinX, kMapMinY, 0) == -1, "CPU pixels released on success");
    } else {
        const int last = map.mipCount() - 1;
        check(!first.texture && map.mipSize(last) == resolution &&
              map.sample(kMapMinX, kMapMinY, last) >= 0, "rectangle fallback still samples");
        check(map.pixelBytes() < 2ULL * resolution * resolution, "large levels skipped");
    }
    std::printf("%d px, %d uploads, retained mip bytes=%zu, points=%zu\n",
                resolution, calls, map.pixelBytes(), map.points().size());
}

// Deliberately truncate the shipped file after the image data has been read.
// The loader must free decoded pixels and accept a valid file on a later call.
void malformedAsset(const std::wstring& path) {
    const auto temp = std::filesystem::temp_directory_path() /
        ("sn2mm-truncated-" + std::to_string(GetCurrentProcessId()) + ".bin");
    const auto source = std::filesystem::path(path);
    check(std::filesystem::copy_file(source, temp), "make private asset copy");
    std::filesystem::resize_file(temp, std::filesystem::file_size(temp) - 1);
    MapAsset bad;
    check(!bad.initAt(temp.c_str()) && !bad.ready(), "short marker block rejected");
    check(bad.pixelBytes() == 0 && bad.points().empty(), "no retained pixels on parse failure");
    exercise(temp.c_str(), 4096, BasemapStage::Unavailable);
    std::filesystem::remove(temp);
    check(bad.initAt(path.c_str(), 1024) && bad.mipCount() == 4, "clean reload after failure");
}

}  // namespace

int main(int argc, char** argv) {
    check(argc == 2, "expected path to the baked asset");
    const auto path = std::filesystem::path(argv[1]).wstring();
    MapAsset baseline;
    check(baseline.initAt(path.c_str()), "load full reference");
    reference = &baseline;
    owner = GetCurrentThreadId();
    std::printf("original retained mip bytes=%zu\n", baseline.pixelBytes());
    for (int size : {1024, 2048, 4096}) {
        exercise(path.c_str(), size, BasemapStage::Textured);
        exercise(path.c_str(), size, BasemapStage::Rectangles);
    }
    exercise((path + L".missing").c_str(), 4096, BasemapStage::Unavailable);
    malformedAsset(path);
    std::puts("basemap_resources: all checks passed");
}
