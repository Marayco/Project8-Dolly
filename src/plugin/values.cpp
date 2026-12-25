#include "plugin/values.h"

namespace dolly {
namespace {
constexpr std::uint32_t kGlobals = 0x8274A4B4;  // chains of {.., .., kind, .., name, file, value, next}, by the low bits of the name
constexpr std::uint8_t kStructure = 0x0A, kName = 0x0D;
std::uint32_t At(std::uint32_t address) {
  std::uint32_t v = 0;
  return address && guest::ReadU32(address, v) ? v : 0;
}
}  // namespace

std::uint32_t Values::Global(std::uint32_t name) {
  for (int names = 0; names < 4; ++names) {
    std::uint32_t one = At(At(kGlobals) + (name & 0x7FFF) * 4);
    for (int i = 0; one && i < 4096 && At(one + 4) != name; ++i) one = At(one + 0x10);
    if (!one || At(one + 4) != name) return 0;
    const auto kind = static_cast<std::uint8_t>(At(one) >> 8);
    if (kind == kStructure) return At(one + 0xC);
    if (kind != kName) return 0;
    name = At(one + 0xC);
  }
  return 0;
}

std::uint32_t Values::Inside(std::uint32_t structure, std::uint32_t name) {
  std::uint32_t one = structure ? At(structure + 4) : 0;
  for (int i = 0; one && i < 256; ++i, one = At(one + 0xC))
    if (At(one + 4) == name) return (At(one) >> 16 & 0x7F) == kStructure ? At(one + 8) : 0;
  return 0;
}
}  // namespace dolly
