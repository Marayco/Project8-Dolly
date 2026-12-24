#pragma once
// The game's shaders smooth the edge of a shadow by hand: four looks at the shadow picture, half a pixel apart, and a blend by where
// between the pixels the point lies. They are told how large the pictures are, so a finer picture needs a shader that looks for itself.
#include <cstdint>
#include <vector>

namespace dolly {
// SPIR-V in, SPIR-V out. Empty when it is not one of the shaders that read the sun's shadows.
std::vector<std::uint32_t> MeasureShadows(const std::uint32_t* code, std::size_t words);
}  // namespace dolly
