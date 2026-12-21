// Engine texture creation is confined to the game thread.
#pragma once

#include <cstdint>

namespace sn2mm {

// Returns the ImGui texture id, or zero to select the rectangle renderer.
// The input is borrowed for this call only.
std::uint64_t uploadBasemap(const std::uint8_t* bgra, int texels);

}  // namespace sn2mm
