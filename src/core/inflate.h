#pragma once
// Unpacks raw deflate data, the form the game's files are kept in.
#include <cstdint>
#include <vector>

namespace dolly {
bool Inflate(const std::vector<std::uint8_t>& in, std::vector<std::uint8_t>& out, std::size_t most = 64u << 20);
}
