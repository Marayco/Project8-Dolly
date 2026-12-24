#pragma once
// The free camera. It replaces the camera of the main view for the length of one drawn frame.
#include <cstdint>

#include "core/math.h"
#include "plugin/input.h"

namespace dolly::camera {
struct Shot {
  Vec3 position;
  Angles angles;
  float fov = 60;  // horizontal degrees
};
void SetFree(bool on);
bool Free();
Shot Current();       // what the main view was last drawn with
void Place(const Shot& shot);
void Fly(const input::Pad& pad, float seconds);

// Around the title's draw: Begin swaps the camera in, End puts the title's own values back.
void Begin();
void End();
}  // namespace dolly::camera
