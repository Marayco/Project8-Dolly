#include "plugin/camera.h"

#include <windows.h>

#include <algorithm>

#include "plugin/guest.h"

namespace dolly::camera {
namespace {
constexpr std::uint32_t kViewportList = 0x82779A70;  // circular, next at +0x20
constexpr std::uint32_t kPosition = 0x70, kRotation = 0x80, kFov = 0xC4;
constexpr std::uint32_t kSavedFrom = 0x70, kSavedSize = 0x78;

bool g_free = false;
Shot g_shot, g_drawn;
Vec3 g_velocity;
Vec3 g_turn;  // yaw, pitch, roll speed
std::uint32_t g_camera = 0;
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
void Place(const Shot& shot) {
  g_shot = shot;
  g_velocity = {};
  g_turn = {};
}

void Fly(const input::Pad& pad, float seconds) {
  if (!g_free) return;
  seconds = std::clamp(seconds, 0.f, 0.1f);
  const auto held = [&](input::Button b) { return (pad.buttons & b) ? 1.f : 0.f; };
  // Units are metres. Squared sticks give fine control near the centre.
  const auto curve = [](float v) { return v * std::fabs(v); };
  const float speed = 6.f * (held(input::kA) ? 4.f : 1.f) * (held(input::kX) ? 0.2f : 1.f);
  const float zoom = std::tan(g_shot.fov * kPi / 360.f);  // a long lens turns more slowly
  const Basis b = ToBasis(g_shot.angles);
  const Vec3 want = (b.right * curve(pad.lx) + b.back * -curve(pad.ly) + Vec3{0, pad.rt - pad.lt, 0}) * speed;
  const Vec3 turn = {-curve(pad.rx) * 2.6f * zoom, curve(pad.ry) * 2.0f * zoom, (held(input::kRb) - held(input::kLb)) * 0.8f};
  const float follow = 1 - std::exp(-seconds / 0.10f);
  g_velocity = g_velocity + (want - g_velocity) * follow;
  g_turn = g_turn + (turn - g_turn) * follow;
  g_shot.position = g_shot.position + g_velocity * seconds;
  g_shot.angles.yaw += g_turn.x * seconds;
  g_shot.angles.pitch = std::clamp(g_shot.angles.pitch + g_turn.y * seconds, -1.55f, 1.55f);
  g_shot.angles.roll += g_turn.z * seconds;
  g_shot.fov = std::clamp(g_shot.fov * std::exp((held(input::kDown) - held(input::kUp)) * 0.7f * seconds), 5.f, 140.f);
}

bool Observe(Shot& title) {
  g_camera = MainCamera();
  if (g_camera && !ReadShot(g_camera, title)) g_camera = 0;
  if (g_camera) g_drawn = title;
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
  guest::WriteFloat(g_camera + kFov, shot->fov);
}

void End() {
  if (g_camera) guest::Write(g_camera + kSavedFrom, g_saved, kSavedSize);
  g_camera = 0;
}
}  // namespace dolly::camera
