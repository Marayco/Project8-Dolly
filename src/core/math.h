#pragma once
// Small vector maths in the game's convention: Y up, a camera looks along its own -Z.
#include <cmath>

namespace dolly {
constexpr double kLongest = 24 * 60 * 60;  // seconds: a file with a later moment in it is damaged
inline constexpr float kPi = 3.14159265358979f;
struct Vec3 {
  float x = 0, y = 0, z = 0;
};
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float Length(Vec3 a) { return std::sqrt(Dot(a, a)); }

struct Basis {
  Vec3 right{1, 0, 0}, up{0, 1, 0}, back{0, 0, 1};
};
// Radians. Zero looks along -Z; positive pitch looks up; positive roll tips the camera clockwise.
struct Angles {
  float yaw = 0, pitch = 0, roll = 0;
};

inline Basis ToBasis(Angles a) {
  const float cy = std::cos(a.yaw), sy = std::sin(a.yaw), cp = std::cos(a.pitch), sp = std::sin(a.pitch);
  Basis b;
  b.back = {sy * cp, -sp, cy * cp};
  const Vec3 right{cy, 0, -sy}, up = Cross(b.back, right);
  const float cr = std::cos(a.roll), sr = std::sin(a.roll);
  b.right = right * cr - up * sr;
  b.up = right * sr + up * cr;
  return b;
}

inline Angles ToAngles(const Basis& b) {
  Angles a;
  a.pitch = -std::asin(std::fmax(-1.f, std::fmin(1.f, b.back.y)));
  a.yaw = std::atan2(b.back.x, b.back.z);
  const Vec3 right{std::cos(a.yaw), 0, -std::sin(a.yaw)}, up = Cross(b.back, right);
  a.roll = std::atan2(-Dot(b.right, up), Dot(b.right, right));
  return a;
}
}  // namespace dolly
