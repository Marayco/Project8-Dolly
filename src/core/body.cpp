#include "core/body.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <vector>

#include "core/path.h"

namespace dolly {
namespace {
Vec3 Row(const Matrix& m, int r) { return {m.m[r * 3], m.m[r * 3 + 1], m.m[r * 3 + 2]}; }
void SetRow(Matrix& m, int r, Vec3 v) { m.m[r * 3] = v.x, m.m[r * 3 + 1] = v.y, m.m[r * 3 + 2] = v.z; }
Vec3 Turn(Vec3 v, const Matrix& by) { return Row(by, 0) * v.x + Row(by, 1) * v.y + Row(by, 2) * v.z; }
Vec3 TurnBack(Vec3 v, const Matrix& by) { return {Dot(v, Row(by, 0)), Dot(v, Row(by, 1)), Dot(v, Row(by, 2))}; }

bool Rigid(const Matrix& m) {
  const Vec3 x = Row(m, 0), y = Row(m, 1), z = Row(m, 2);
  const auto one = [](float v) { return std::fabs(v - 1) < 0.01f; };
  return one(Dot(x, x)) && one(Dot(y, y)) && one(Dot(z, z)) && one(Dot(Cross(x, y), z));
}

// Between two directions, for parts that are rigid.
float Cosine(const Matrix& a, const Matrix& b) { return (Dot(Row(a, 0), Row(b, 0)) + Dot(Row(a, 1), Row(b, 1)) + Dot(Row(a, 2), Row(b, 2)) - 1) / 2; }
float Angle(const Matrix& a, const Matrix& b) { return Rigid(a) && Rigid(b) ? std::acos(std::clamp(Cosine(a, b), -1.f, 1.f)) : 0.f; }

Matrix Blend(const Matrix& a, const Matrix& b, float t) {
  Matrix out;
  for (int k = 0; k < 12; ++k) out.m[k] = a.m[k] + (b.m[k] - a.m[k]) * t;
  if (!Rigid(a) || !Rigid(b)) return out;
  const Basis turned = ToBasis(Slerp(ToQuat({Row(a, 0), Row(a, 1), Row(a, 2)}), ToQuat({Row(b, 0), Row(b, 1), Row(b, 2)}), t));
  SetRow(out, 0, turned.right), SetRow(out, 1, turned.up), SetRow(out, 2, turned.back);
  return out;
}
float Middle(std::vector<float>& of) {
  const auto middle = of.begin() + of.size() / 2;
  std::nth_element(of.begin(), middle, of.end());
  return *middle;
}
}  // namespace

bool Finite(const Matrix& m) {
  return std::all_of(std::begin(m.m), std::end(m.m), [](float f) { return std::isfinite(f); });
}

bool Jumped(Vec3 a, Vec3 b, float seconds) { return Length(b - a) > std::max(1.f, 60 * seconds); }

void BlendBody(const Matrix* a, const Matrix* b, std::size_t parts, float t, float seconds, Matrix* out) {
  if (!parts) return;
  const Matrix* nearest = t < 0.5f ? a : b;
  const auto same = [&](const Matrix* from) { std::memcpy(out, from, parts * sizeof(Matrix)); };
  if (t <= 0 || t >= 1) return same(nearest);
  if (Jumped(Row(a[0], 3), Row(b[0], 3), seconds)) return same(nearest);
  // The game turns the base round between two frames when the skater changes his stance, and turns the bones back by as much.
  // Measured from the later base the bones of the earlier frame are where they were, and there is nothing left to turn.
  static thread_local std::vector<Matrix> from;
  static thread_local std::vector<float> steps;
  from.assign(a, a + parts);
  const float turned = Cosine(a[0], b[0]), most = std::clamp(26 * seconds, 0.8f, 3.f);
  if (turned < 0.87f && Rigid(a[0]) && Rigid(b[0])) {
    static thread_local std::vector<Matrix> back;
    static thread_local std::vector<float> left;
    back.assign(a, a + parts);
    steps.clear(), left.clear();
    for (int r = 0; r < 3; ++r) SetRow(back[0], r, Row(b[0], r));
    for (std::size_t i = 1; i < parts; ++i) {
      Matrix m;
      for (int r = 0; r < 4; ++r) SetRow(m, r, TurnBack(Turn(Row(a[i], r), a[0]), b[0]));
      steps.push_back(Length(Row(a[i], 3) - Row(b[i], 3))), left.push_back(Length(Row(m, 3) - Row(b[i], 3)));
      // A few parts are not turned back.
      if (left.back() + 0.2f * Angle(m, b[i]) <= steps.back() + 0.2f * Angle(a[i], b[i])) back[i] = m;
    }
    if (parts > 1 && Middle(left) < 0.5f * Middle(steps)) from.swap(back);
    // Or he does turn. More than anyone can in that time is a cut.
    else if (turned < std::cos(most)) {
      same(nearest);
      return SetRow(out[0], 3, Row(a[0], 3) + (Row(b[0], 3) - Row(a[0], 3)) * t);  // with whatever it stands on
    }
  }
  // Most of the body somewhere else is a cut in the animation, as when he is back on his feet after a fall.
  steps.clear();
  for (std::size_t i = 1; i < parts; ++i) steps.push_back(Length(Row(from[i], 3) - Row(b[i], 3)));
  if (steps.size() > 1 && Middle(steps) > std::max(0.4f, 24 * seconds)) return same(nearest);
  // Half of a turn that is too far for the time is a place where the part never was.
  for (std::size_t i = 0; i < parts; ++i) out[i] = i && Angle(from[i], b[i]) > most ? (t < 0.5f ? from[i] : b[i]) : Blend(from[i], b[i], t);
}
}  // namespace dolly
