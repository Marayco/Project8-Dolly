#pragma once
// Reads the controller the title reads, and can keep it from the title while Dolly is flying the camera.
#include <cstdint>

namespace dolly::input {
enum Button : std::uint16_t {
  kUp = 1, kDown = 2, kLeft = 4, kRight = 8, kStart = 16, kBack = 32, kL3 = 64, kR3 = 128, kLb = 256, kRb = 512,
  kA = 0x1000, kB = 0x2000, kX = 0x4000, kY = 0x8000
};
struct Pad {
  std::uint16_t buttons = 0;
  float lt = 0, rt = 0, lx = 0, ly = 0, rx = 0, ry = 0;  // dead zones removed, sticks -1 to 1
};
bool Install();
void Remove();
Pad Read();
void KeepFromGame(bool keep);
}  // namespace dolly::input
