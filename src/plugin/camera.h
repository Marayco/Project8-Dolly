#pragma once
// The main view's camera. Dolly replaces it for the length of one drawn frame, so the title's own camera never notices.
#include <cstdint>

#include "core/math.h"
#include "plugin/input.h"

namespace dolly::camera {
struct Shot {
  Vec3 position;
  Angles angles;
  float fov = 60;  // horizontal degrees
};
void SetFree(bool on);  // starts from the view on screen
bool Free();
Shot Current();         // the view last drawn, whoever chose it
void Place(const Shot& shot);
void Fly(const input::Pad& pad, float seconds);

// Around the title's draw: Observe reads the title's camera, Begin swaps a shot in, End puts the title's values back.
bool Observe(Shot& title);
void Begin(const Shot* shot);  // the free camera wins over shot; null leaves the title's camera
void End();
}  // namespace dolly::camera
