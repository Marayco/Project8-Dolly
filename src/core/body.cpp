#include "core/body.h"

#include <cmath>
#include <iterator>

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
Matrix Times(const Matrix& a, const Matrix& by) {
  Matrix out;
  for (int r = 0; r < 4; ++r) SetRow(out, r, Turn(Row(a, r), by));
  SetRow(out, 3, Row(out, 3) + Row(by, 3));
  return out;
}

// Between the directions of two parts, for those that are rigid.
float Cosine(const Matrix& a, const Matrix& b) { return (Dot(Row(a, 0), Row(b, 0)) + Dot(Row(a, 1), Row(b, 1)) + Dot(Row(a, 2), Row(b, 2)) - 1) / 2; }
float Angle(const Matrix& a, const Matrix& b) { return Rigid(a) && Rigid(b) ? std::acos(std::clamp(Cosine(a, b), -1.f, 1.f)) : 0.f; }

float Middle(std::vector<float>& of) {
  if (of.empty()) return 0;
  const auto middle = of.begin() + of.size() / 2;
  std::nth_element(of.begin(), middle, of.end());
  return *middle;
}
// How far all of a body turned at least. In a flip the wheels and the deck turn on their own.
float Turned(const std::vector<Matrix>& a, const std::vector<Matrix>& b) {
  float least = 2 * kPi;
  for (std::size_t i = a.size() > 1; i < a.size(); ++i) least = std::min(least, Angle(a[i], b[i]));
  return least;
}
float Fastest(float seconds) { return std::clamp(26 * seconds, 0.8f, 3.f); }  // more than any part turns in that time

// Whether what is seen in one frame is not on its way to what is seen in the next.
bool Cut(const std::vector<Matrix>& a, const std::vector<Matrix>& b, float seconds, bool rigid) {
  Vec3 moved = Row(b[0], 3) - Row(a[0], 3);
  if (Jumped({}, moved, seconds)) return true;
  if (!rigid) moved = {};  // the parts are measured from the base already
  if (rigid && Turned(a, b) > Fastest(seconds)) return true;
  static std::vector<float> steps;
  steps.clear();
  for (std::size_t i = 1; i < a.size(); ++i) steps.push_back(Length(Row(b[i], 3) - Row(a[i], 3) - moved));
  return Middle(steps) > std::max(0.4f, 24 * seconds);  // as when he is back on his feet after a fall
}

// How much a frame that is not there has of the two next to it, so that things go on as they were going.
Vec3 Mirror(Vec3 middle, Vec3 other) { return middle * 2 - other; }
float Dot(Quat a, Quat b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
Quat Mix(Quat a, float x, Quat b, float y) { return {a.x * x + b.x * y, a.y * x + b.y * y, a.z * x + b.z * y, a.w * x + b.w * y}; }
Quat Mirror(Quat middle, Quat other) { return Mix(middle, 2 * Dot(middle, other), other, -1); }
}  // namespace

bool Finite(const Matrix& m) {
  return std::all_of(std::begin(m.m), std::end(m.m), [](float f) { return std::isfinite(f); });
}

bool Jumped(Vec3 a, Vec3 b, float seconds) { return Length(b - a) > std::max(1.f, 60 * seconds); }

std::vector<Joint> FindJoints(std::size_t parts, std::size_t frames, const std::function<const Matrix*(std::size_t)>& pose) {
  std::vector<Joint> out(parts);
  const std::size_t looks = std::min<std::size_t>(frames, 60);
  if (looks < 2 || parts < 3) return out;
  std::vector<const Matrix*> at(looks);
  for (std::size_t k = 0; k < looks; ++k) at[k] = pose(k * (frames - 1) / (looks - 1));
  std::vector<float> best(parts, 0.03f);  // metres, or it is no joint
  for (std::size_t i = 1; i < parts; ++i)
    for (std::size_t j = i + 1; j < parts; ++j) {
      // The spot x that both put in the same place: x * (turn of i - turn of j) = place of j - place of i, in every frame.
      double m[3][3] = {}, v[3] = {}, all = 0;
      for (const Matrix* p : at) {
        const Matrix &a = p[i], &b = p[j];
        Vec3 d[3];
        for (int r = 0; r < 3; ++r) d[r] = Row(a, r) - Row(b, r);
        const Vec3 apart = Row(b, 3) - Row(a, 3);
        for (int r = 0; r < 3; ++r) {
          for (int c = 0; c < 3; ++c) m[r][c] += dolly::Dot(d[r], d[c]);
          v[r] += dolly::Dot(d[r], apart);
        }
        all += dolly::Dot(apart, apart);
      }
      const double turned = (m[0][0] + m[1][1] + m[2][2]) / looks;
      if (turned < 1e-3) continue;  // they move as one, and any spot would do
      for (int r = 0; r < 3; ++r) m[r][r] += 1e-5 * looks;
      const auto minor = [&](int r, int c) { return m[(r + 1) % 3][(c + 1) % 3] * m[(r + 2) % 3][(c + 2) % 3] - m[(r + 1) % 3][(c + 2) % 3] * m[(r + 2) % 3][(c + 1) % 3]; };
      const double size = m[0][0] * minor(0, 0) + m[0][1] * minor(0, 1) + m[0][2] * minor(0, 2);
      if (!(size > 0)) continue;
      double x[3], off = all;
      for (int r = 0; r < 3; ++r) x[r] = (minor(0, r) * v[0] + minor(1, r) * v[1] + minor(2, r) * v[2]) / size;
      for (int r = 0; r < 3; ++r) off -= x[r] * v[r];
      const float metres = static_cast<float>(std::sqrt(std::max(0., off) / looks / turned));
      for (const std::size_t part : {i, j})
        if (metres < best[part]) best[part] = metres, out[part] = {{static_cast<float>(x[0]), static_cast<float>(x[1]), static_cast<float>(x[2])}, true};
    }
  return out;
}

Matrix HalfTurn(const Matrix& base) {
  Matrix out = base;
  for (const int k : {0, 1, 2, 6, 7, 8}) out.m[k] = -out.m[k];
  return out;
}

bool HalfTurned(const Matrix* before, const Matrix* after, std::size_t parts) {
  if (Angle(before[0], after[0]) < 2.4f) return false;
  const Matrix other = HalfTurn(after[0]);
  float turned = 2 * kPi, left = Angle(before[0], other);
  for (std::size_t i = 1; i < parts; ++i) {
    const Matrix was = Times(before[i], before[0]);
    turned = std::min(turned, Angle(was, Times(after[i], after[0]))), left = std::min(left, Angle(was, Times(after[i], other)));
  }
  return turned > 2.4f && left < 1;  // or the parts were turned back and nothing is to be seen of it
}

void Weigh(float t, float (&out)[4]) {
  const float s = 1 - t;
  out[0] = s * s * s / 6, out[3] = t * t * t / 6;
  out[1] = (3 * t * t * t - 6 * t * t + 4) / 6, out[2] = 1 - out[0] - out[1] - out[3];
}

void SmoothBody(const Still (&frames)[4], std::size_t parts, float t, const Joint* joints, Matrix* out) {
  if (!parts) return;
  // In the world, as the game turns the base round between two frames when the skater changes his stance, and turns the bones
  // back by as much.
  static std::vector<Matrix> world[4];
  bool there[4];
  const int near = t < 0.5f ? 1 : 2, far = 3 - near;
  const bool rigid = std::all_of(std::begin(frames), std::end(frames), [](const Still& f) { return !f.parts || Rigid(f.base); });
  for (int k = 0; k < 4; ++k) {
    if (there[k] = frames[k].parts != nullptr; !there[k]) continue;
    world[k].resize(parts);
    world[k][0] = frames[k].base;
    for (std::size_t i = 1; i < parts; ++i) world[k][i] = rigid ? Times(frames[k].parts[i], frames[k].base) : frames[k].parts[i];
  }
  // From the nearest frame outwards, until there is a cut.
  const auto apart = [&](int a, int b) { return static_cast<float>(std::fabs(frames[b].time - frames[a].time)); };
  const auto reach = [&](int from, int to) {
    if (!there[from] || !there[to]) return there[to] = false;
    return there[to] = !Cut(world[std::min(from, to)], world[std::max(from, to)], apart(from, to), rigid);
  };
  reach(near, far), reach(near, near == 1 ? 0 : 3), reach(far, far == 1 ? 0 : 3);
  float weight[4];
  Weigh(t, weight);
  // The frames that are not there go on as the ones next to them were going.
  const auto fill = [&](auto& v, const bool (&there)[4]) {
    const int before = near == 1 ? 0 : 3;
    if (!there[far]) v[far] = there[before] ? Mirror(v[near], v[before]) : v[near];
    if (!there[before]) v[before] = there[far] ? Mirror(v[near], v[far]) : v[near];
    if (const int last = far == 1 ? 0 : 3; !there[last]) v[last] = Mirror(v[far], v[near]);
  };
  for (std::size_t i = 0; i < parts; ++i) {
    bool firm = true, wild = false;
    for (int k = 0; k < 4; ++k) firm = firm && (!there[k] || Rigid(world[k][i]));
    if (!firm) {
      Vec3 rows[4][4];
      for (int k = 0; k < 4; ++k)
        for (int r = 0; r < 4 && there[k]; ++r) rows[r][k] = Row(world[k][i], r);
      for (int r = 0; r < 4; ++r) {
        fill(rows[r], there);
        SetRow(out[i], r, rows[r][0] * weight[0] + rows[r][1] * weight[1] + rows[r][2] * weight[2] + rows[r][3] * weight[3]);
      }
      continue;
    }
    const bool joint = i && joints && joints[i].known;
    bool has[4], fast[4] = {};
    std::copy(there, there + 4, has);
    Vec3 place[4];
    Quat facing[4];
    for (int k = 0; k < 4; ++k) {
      if (!there[k]) continue;
      const Matrix& m = world[k][i];
      place[k] = joint ? Turn(joints[i].at, m) + Row(m, 3) : Row(m, 3);
      facing[k] = ToQuat({Row(m, 0), Row(m, 1), Row(m, 2)});
      if (k && there[k - 1]) wild = (fast[k] = Angle(world[k - 1][i], m) > Fastest(apart(k - 1, k))) || wild;
    }
    if (wild && !joint && i) {
      // Halfway through a turn like that is a place where the part never was, when nobody knows what it turned about. So it is a
      // cut for this part alone, and it goes along with the body.
      has[far] = has[far] && !fast[2];
      if (near == 1) has[0] = has[0] && !fast[1], has[3] = has[3] && has[2] && !fast[3];
      else has[3] = has[3] && !fast[3], has[0] = has[0] && has[1] && !fast[1];
      for (int k = 0; k < 4 && rigid; ++k)
        if (there[k]) place[k] = place[k] - Row(world[k][0], 3);
    }
    fill(place, has);
    Vec3 at = place[0] * weight[0] + place[1] * weight[1] + place[2] * weight[2] + place[3] * weight[3];
    if (wild && !joint && i && rigid) at = at + Row(out[0], 3);
    if (wild && !i) {
      out[0] = world[near][0];  // the base says only what the bones are measured from
      SetRow(out[0], 3, at);
      continue;
    }
    for (int k = 1; k < 4; ++k)
      if (there[k] && there[k - 1] && Dot(facing[k], facing[k - 1]) < 0) facing[k] = Mix(facing[k], -1, facing[k], 0);
    fill(facing, has);
    Quat turn = Mix(Mix(facing[0], weight[0], facing[1], weight[1]), 1, Mix(facing[2], weight[2], facing[3], weight[3]), 1);
    const float size = std::sqrt(Dot(turn, turn));
    turn = size > 0.01f ? Mix(turn, 1 / size, turn, 0) : facing[near];
    const Basis b = ToBasis(turn);
    SetRow(out[i], 0, b.right), SetRow(out[i], 1, b.up), SetRow(out[i], 2, b.back);
    SetRow(out[i], 3, joint ? at - Turn(joints[i].at, out[i]) : at);
  }
  if (!rigid) return;
  for (std::size_t i = 1; i < parts; ++i) {
    SetRow(out[i], 3, Row(out[i], 3) - Row(out[0], 3));
    for (int r = 0; r < 4; ++r) SetRow(out[i], r, TurnBack(Row(out[i], r), out[0]));
  }
}
}  // namespace dolly
