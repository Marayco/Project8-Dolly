#include "plugin/camera.h"

#include <windows.h>

#include <algorithm>
#include <cmath>

#include "plugin/guest.h"

namespace dolly::camera {
namespace {
constexpr std::uint32_t kViewportList = 0x82779A70;  // circular, next at +0x20
constexpr std::uint32_t kPosition = 0x70, kRotation = 0x80, kFov = 0xC4;
// The title works kFov out from these each time it draws, so a zoom has to go into the first: the angle asked for, what its tangent is
// divided by, and what it is multiplied by for every camera.
constexpr std::uint32_t kAskedFov = 0xC0, kNarrower = 0xD8, kWider = 0x826E4ADC;
constexpr std::uint32_t kSavedFrom = 0x70, kSavedSize = 0x78;

bool g_free = false;
Shot g_shot, g_drawn;
Vec3 g_velocity;
Vec3 g_pending;  // yaw and pitch the mouse asked for and the camera has not made yet
float g_roll = 0, g_zoom = 0;
bool g_level = false;
std::uint32_t g_camera = 0;
float g_near = 0.1f, g_far = 1000;
std::uint8_t g_saved[kSavedSize];

// The player's view is the first active viewport the title draws the world for; 0x1800 marks helper views.
std::uint32_t MainCamera() {
  std::uint32_t head = 0, node = 0;
  if (!guest::ReadU32(kViewportList, head) || !guest::ReadU32(head + 0x20, node)) return 0;
  for (int i = 0; i < 64 && node && node != head; ++i) {
    std::uint32_t view = 0, flags = 0, camera = 0;
    if (!guest::ReadU32(node, view) || !guest::ReadU32(view + 0x18, flags)) return 0;
    if ((flags & 0x1810) == 0x10 && guest::ReadU32(view + 0x24, camera) && camera) return camera;
    if (!guest::ReadU32(node + 0x20, node)) return 0;
  }
  return 0;
}

bool ReadShot(std::uint32_t camera, Shot& out) {
  float p[3], m[12];
  if (!guest::ReadFloats(camera + kPosition, p, 3) || !guest::ReadFloats(camera + kRotation, m, 12) ||
      !guest::ReadFloat(camera + kFov, out.fov))
    return false;
  out.position = {p[0], p[1], p[2]};
  out.angles = ToAngles({{m[0], m[1], m[2]}, {m[4], m[5], m[6]}, {m[8], m[9], m[10]}});
  return true;
}
}  // namespace

void SetFree(bool on) {
  if (on && !g_free) Place(g_drawn);
  g_free = on;
}
bool Free() { return g_free; }
Shot Current() { return g_drawn; }
void Planes(float& near_plane, float& far_plane) { near_plane = g_near, far_plane = g_far; }
void Place(const Shot& shot) {
  g_shot = shot;
  g_velocity = {};
  g_pending = {};
  g_roll = g_zoom = 0;
  g_level = false;
}
void Level() {
  g_shot.angles.roll = std::remainder(g_shot.angles.roll, 2 * kPi);
  g_level = true;
}

void Fly(const Flight& f, float seconds) {
  if (!g_free) return;
  seconds = std::clamp(seconds, 0.f, 0.1f);
  constexpr float kPerCount = 0.0024f;  // radians a mouse count turns at 60 degrees
  const float lens = std::tan(g_shot.fov * kPi / 360.f) / std::tan(kPi / 6);  // a long lens turns more slowly
  const Basis b = ToBasis(g_shot.angles);
  const Vec3 want = (b.right * f.move.x + b.back * -f.move.z + Vec3{0, f.move.y, 0}) * f.speed;
  // Everything eases towards what the hands ask for, so starts, stops and mouse steps do not show in the picture.
  const auto ease = [&](float time) { return 1 - std::exp(-seconds / time); };
  g_velocity = g_velocity + (want - g_velocity) * ease(0.10f);
  g_pending = g_pending + Vec3{f.look_x * kPerCount * lens, f.look_y * kPerCount * lens, 0};
  const Vec3 turn = g_pending * ease(0.035f);
  g_pending = g_pending - turn;
  g_roll += (f.roll * 0.8f - g_roll) * ease(0.10f);
  g_zoom += f.zoom * 0.09f;
  const float zoom = g_zoom * ease(0.08f);
  g_zoom -= zoom;
  g_shot.position = g_shot.position + g_velocity * seconds;
  g_shot.angles.yaw -= turn.x;
  g_shot.angles.pitch = std::clamp(g_shot.angles.pitch - turn.y, -1.55f, 1.55f);
  g_shot.angles.roll += g_roll * seconds;
  if (f.roll) g_level = false;
  if (g_level) {
    g_shot.angles.roll -= g_shot.angles.roll * ease(0.07f);
    if (std::fabs(g_shot.angles.roll) < 1e-4f) g_shot.angles.roll = 0, g_roll = 0, g_level = false;
  }
  g_shot.fov = std::clamp(g_shot.fov * std::exp(-zoom), 5.f, 140.f);
}

bool Observe(Shot& title) {
  g_camera = MainCamera();
  if (g_camera && !ReadShot(g_camera, title)) g_camera = 0;
  if (g_camera) g_drawn = title;
  float planes[2];
  if (g_camera && guest::ReadFloat(g_camera + 0xCC, planes[0]) && guest::ReadFloat(g_camera + 0xD0, planes[1]) && planes[0] > 0 && planes[1] > planes[0]) g_near = planes[0], g_far = planes[1];
  return g_camera != 0;
}

void Begin(const Shot* shot) {
  if (g_free) shot = &g_shot;
  if (!shot || !g_camera || !guest::Read(g_camera + kSavedFrom, g_saved, kSavedSize)) {
    g_camera = 0;
    return;
  }
  g_drawn = *shot;
  const Basis b = ToBasis(shot->angles);
  const float p[4] = {shot->position.x, shot->position.y, shot->position.z, 1};
  const float m[12] = {b.right.x, b.right.y, b.right.z, 0, b.up.x, b.up.y, b.up.z, 0, b.back.x, b.back.y, b.back.z, 0};
  guest::WriteFloats(g_camera + kPosition, p, 4);
  guest::WriteFloats(g_camera + kRotation, m, 12);
  float narrower = 1, wider = 1;
  if (!guest::ReadFloat(g_camera + kNarrower, narrower) || !guest::ReadFloat(kWider, wider) || !(narrower > 0) || !(wider > 0)) narrower = wider = 1;
  guest::WriteFloat(g_camera + kAskedFov, 360 / kPi * std::atan(std::tan(shot->fov * kPi / 360) * narrower / wider));
  guest::WriteFloat(g_camera + kFov, shot->fov);
}

void End() {
  if (g_camera) guest::Write(g_camera + kSavedFrom, g_saved, kSavedSize);
  g_camera = 0;
}
}  // namespace dolly::camera
