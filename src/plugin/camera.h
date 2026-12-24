#pragma once
// The main view's camera. Dolly replaces it for the length of one drawn frame, so the title's own camera never notices.
#include <cstdint>

#include "core/math.h"

namespace dolly::camera {
struct Shot {
  Vec3 position;
  Angles angles;
  float fov = 60;  // horizontal degrees
};
void SetFree(bool on);  // starts from the view on screen
bool Free();
Shot Current();         // the view last drawn, whoever chose it
void Planes(float& near_plane, float& far_plane);  // of the title's depth, metres
void Place(const Shot& shot);
void Level();  // turns the horizon straight
struct Flight {
  Vec3 move;                       // right, up and forward, -1 to 1
  float look_x = 0, look_y = 0;    // mouse counts, right and down
  float roll = 0;                  // -1 to 1, clockwise
  float zoom = 0;                  // wheel steps, positive goes in
  float speed = 6;                 // metres a second
};
void Fly(const Flight& flight, float seconds);

// Around the title's draw: Observe reads the title's camera, Begin swaps a shot in, End puts the title's values back.
bool Observe(Shot& title);
void Begin(const Shot* shot);  // the free camera wins over shot; null leaves the title's camera
void End();
}  // namespace dolly::camera
