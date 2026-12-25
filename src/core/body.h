#pragma once
// One body at a moment: where it is in the world, then its bones measured from there.
#include <algorithm>
#include <cstddef>
#include <functional>
#include <vector>

#include "core/math.h"

namespace dolly {
// Rotation rows then position: three axes of a rigid or scaled bone.
struct Matrix {
  float m[12];
};
bool Finite(const Matrix& m);  // twelve real numbers
bool Jumped(Vec3 a, Vec3 b, float seconds);  // further than anything here travels in that time

// The spot a part turns about, in the part's own space. Halfway through a turn that spot is where it should be, and the part is
// round it. Nothing in the game says where it is, but it is the one place that a part and its neighbour always agree on.
struct Joint {
  Vec3 at;
  bool known = false;
};
std::vector<Joint> FindJoints(std::size_t parts, std::size_t frames, const std::function<const Matrix*(std::size_t)>& pose);

struct Still {
  const Matrix* parts = nullptr;  // null before the first frame and after the last
  Matrix base{};                  // used for the first part
  double time = 0;
};
// A body is recorded 60 times a second. Straight lines from one frame to the next show a corner at every frame in slow motion, so
// it follows a curve that runs smoothly past four frames in a row. The moment is t (0 to 1) of the way through the middle two.
struct Moment {
  std::size_t frame = 0;  // the first of the middle two
  float t = 0;
};
void Weigh(float t, float (&out)[4]);  // how much each of the four counts
void SmoothBody(const Still (&frames)[4], std::size_t parts, float t, const Joint* joints, Matrix* out);

// The game turns the skateboard half round in one frame, as nobody sees which end is which.
bool HalfTurned(const Matrix* before, const Matrix* after, std::size_t parts);
Matrix HalfTurn(const Matrix& base);

// The frames are not evenly spaced. Their times follow the same curve, so what moves evenly still does.
template <class TimeOf>
Moment Find(double at, std::size_t count, const TimeOf& time) {
  if (count < 2 || at <= time(0)) return {};
  if (at >= time(count - 1)) return {count - 2, 1};
  const auto beyond = [&](std::ptrdiff_t i) {
    const auto n = static_cast<std::ptrdiff_t>(count);
    return i < 0 ? 2 * time(0) - time(1) : i >= n ? 2 * time(n - 1) - time(n - 2) : static_cast<double>(time(i));
  };
  const auto passes = [&](std::size_t i, double t) {
    const auto k = static_cast<std::ptrdiff_t>(i);
    const double s = 1 - t;
    return (s * s * s * beyond(k - 1) + (3 * t * t * t - 6 * t * t + 4) * beyond(k) + (3 * s * s * s - 6 * s * s + 4) * beyond(k + 1) + t * t * t * beyond(k + 2)) / 6;
  };
  std::size_t low = 0, high = count - 1;
  while (high - low > 1) {
    const std::size_t middle = (low + high) / 2;
    (passes(middle, 0) <= at ? low : high) = middle;
  }
  double from = 0, to = 1;
  for (int i = 0; i < 30; ++i) {
    const double middle = (from + to) / 2;
    (passes(low, middle) <= at ? from : to) = middle;
  }
  return {low, static_cast<float>(from)};
}
}  // namespace dolly
