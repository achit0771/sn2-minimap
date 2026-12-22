#pragma once

namespace sn2mm {

inline constexpr int kDefaultBasemapTexels = 2048;

constexpr bool isBasemapTextureSize(double texels) {
    return texels == 1024 || texels == 2048 || texels == 4096;
}

}  // namespace sn2mm
