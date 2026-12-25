#include "core/path.h"

#include <algorithm>
#include <cstdio>
#include <sstream>

namespace dolly {
namespace {
constexpr double kSameKey = 0.01;
constexpr std::size_t kMaxUndo = 200;
const char* const kEaseNames[] = {"smooth", "linear", "in", "out", "inout", "hold"};

float Eased(Ease e, float t) {
  switch (e) {
    case Ease::In: return t * t;
    case Ease::Out: return t * (2 - t);
    case Ease::InOut: return t * t * (3 - 2 * t);
    case Ease::Hold: return 0;
    default: return t;
  }
}

// Hermite through b and c with tangents from the uneven key times, limited so a value never overshoots its keys.
float Curve(float a, float b, float c, float d, double ta, double tb, double tc, double td, float t, bool limit) {
  const float span = static_cast<float>(tc - tb);
  const auto slope = [](float v0, float v1, double t0, double t1) { return t1 > t0 ? static_cast<float>((v1 - v0) / (t1 - t0)) : 0.f; };
  const float s0 = slope(a, b, ta, tb), s1 = slope(b, c, tb, tc), s2 = slope(c, d, tc, td);
  const auto tangent = [&](float l, float r, double tl, double tr, bool end) {
    if (end) return limit ? 0.f : s1;
    if (limit) {
      if (l * r <= 0) return 0.f;
      return std::copysign(std::min({std::fabs(l + r) * 0.5f, 3 * std::fabs(l), 3 * std::fabs(r)}), l);
    }
    const float total = static_cast<float>(tl + tr);
    return static_cast<float>((l * tr + r * tl) / total);
  };
  const float m0 = tangent(s0, s1, tb - ta, tc - tb, ta == tb) * span;
  const float m1 = tangent(s1, s2, tc - tb, td - tc, tc == td) * span;
  const float t2 = t * t, t3 = t2 * t;
  return (2 * t3 - 3 * t2 + 1) * b + (t3 - 2 * t2 + t) * m0 + (3 * t2 - 2 * t3) * c + (t3 - t2) * m1;
}
}  // namespace

Quat ToQuat(const Basis& b) {
  const float m00 = b.right.x, m01 = b.up.x, m02 = b.back.x, m10 = b.right.y, m11 = b.up.y, m12 = b.back.y, m20 = b.right.z, m21 = b.up.z, m22 = b.back.z;
  const float trace = m00 + m11 + m22;
  Quat q;
  if (trace > 0) {
    const float s = std::sqrt(trace + 1) * 2;
    q = {(m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, s / 4};
  } else if (m00 > m11 && m00 > m22) {
    const float s = std::sqrt(1 + m00 - m11 - m22) * 2;
    q = {s / 4, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s};
  } else if (m11 > m22) {
    const float s = std::sqrt(1 + m11 - m00 - m22) * 2;
    q = {(m01 + m10) / s, s / 4, (m12 + m21) / s, (m02 - m20) / s};
  } else {
    const float s = std::sqrt(1 + m22 - m00 - m11) * 2;
    q = {(m02 + m20) / s, (m12 + m21) / s, s / 4, (m10 - m01) / s};
  }
  return q;
}

Basis ToBasis(Quat q) {
  const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
  if (n > 0) q = {q.x / n, q.y / n, q.z / n, q.w / n};
  Basis b;
  b.right = {1 - 2 * (q.y * q.y + q.z * q.z), 2 * (q.x * q.y + q.w * q.z), 2 * (q.x * q.z - q.w * q.y)};
  b.up = {2 * (q.x * q.y - q.w * q.z), 1 - 2 * (q.x * q.x + q.z * q.z), 2 * (q.y * q.z + q.w * q.x)};
  b.back = {2 * (q.x * q.z + q.w * q.y), 2 * (q.y * q.z - q.w * q.x), 1 - 2 * (q.x * q.x + q.y * q.y)};
  return b;
}

Quat Slerp(Quat a, Quat b, float t) {
  float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
  if (d < 0) b = {-b.x, -b.y, -b.z, -b.w}, d = -d;
  float u = 1 - t, v = t;
  if (d < 0.9995f) {
    const float angle = std::acos(d), s = std::sin(angle);
    u = std::sin(u * angle) / s;
    v = std::sin(v * angle) / s;
  }
  Quat q{a.x * u + b.x * v, a.y * u + b.y * v, a.z * u + b.z * v, a.w * u + b.w * v};
  const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
  return {q.x / n, q.y / n, q.z / n, q.w / n};
}

void Path::Remember() {
  undo_.push_back(state_);
  if (undo_.size() > kMaxUndo) undo_.erase(undo_.begin());
  redo_.clear();
  ++steps_;
}

int Path::Set(const Key& key) {
  Remember();
  auto at = std::find_if(state_.keys.begin(), state_.keys.end(), [&](const Key& k) { return std::fabs(k.time - key.time) < kSameKey; });
  if (at != state_.keys.end()) {
    *at = key;
  } else {
    at = std::upper_bound(state_.keys.begin(), state_.keys.end(), key.time, [](double t, const Key& k) { return t < k.time; });
    at = state_.keys.insert(at, key);
  }
  return static_cast<int>(at - state_.keys.begin());
}

bool Path::Remove(int index) {
  if (index < 0 || index >= static_cast<int>(state_.keys.size())) return false;
  Remember();
  state_.keys.erase(state_.keys.begin() + index);
  return true;
}

bool Path::Move(int index, double time) {
  if (index < 0 || index >= static_cast<int>(state_.keys.size())) return false;
  for (int i = 0; i < static_cast<int>(state_.keys.size()); ++i)
    if (i != index && std::fabs(state_.keys[i].time - time) < kSameKey) return false;
  Remember();
  state_.keys[index].time = time;
  std::sort(state_.keys.begin(), state_.keys.end(), [](const Key& a, const Key& b) { return a.time < b.time; });
  return true;
}

bool Path::Edit(int index, const Key& key) {
  if (index < 0 || index >= static_cast<int>(state_.keys.size())) return false;
  Remember();
  const double time = state_.keys[index].time;
  state_.keys[index] = key;
  state_.keys[index].time = time;
  return true;
}

void Path::Change(const Rules& rules, std::vector<Key> keys) {
  Remember();
  state_ = {rules, std::move(keys)};
}

void Path::Clear() {
  Remember();
  state_.keys.clear();
}

bool Path::Undo() {
  if (undo_.empty()) return false;
  redo_.push_back(state_);
  state_ = std::move(undo_.back());
  undo_.pop_back();
  return true;
}

bool Path::Redo() {
  if (redo_.empty()) return false;
  undo_.push_back(state_);
  state_ = std::move(redo_.back());
  redo_.pop_back();
  return true;
}

bool Path::Evaluate(double time, Vec3 skater, Sample& out) const {
  if (state_.keys.empty()) return false;
  const int last = static_cast<int>(state_.keys.size()) - 1;
  int i = 0;
  while (i < last && state_.keys[i + 1].time <= time) ++i;
  const int j = std::min(i + 1, last);
  const Key &b = state_.keys[i], &c = state_.keys[j], &a = state_.keys[std::max(i - 1, 0)], &d = state_.keys[std::min(j + 1, last)];
  float t = 0;
  if (j > i && time > b.time) t = Eased(b.ease, static_cast<float>((time - b.time) / (c.time - b.time)));
  const auto along = [&](auto member) {
    if (t <= 0) return member(b);
    if (b.ease == Ease::Linear) return member(b) + (member(c) - member(b)) * t;
    return Curve(member(a), member(b), member(c), member(d), a.time, b.time, c.time, d.time, t, false);
  };
  out.position = {along([](const Key& k) { return k.position.x; }), along([](const Key& k) { return k.position.y; }), along([](const Key& k) { return k.position.z; })};
  if (state_.rules.frame == Frame::Follow) out.position = out.position + skater;
  out.fov = t <= 0 ? b.fov : b.ease == Ease::Linear ? b.fov + (c.fov - b.fov) * t : Curve(a.fov, b.fov, c.fov, d.fov, a.time, b.time, c.time, d.time, t, true);
  const float roll = b.angles.roll + (c.angles.roll - b.angles.roll) * (b.ease == Ease::Smooth ? t * t * (3 - 2 * t) : t);
  Angles look;
  if (state_.rules.aim == Aim::LookAt) {
    const Vec3 to = skater + state_.rules.look_offset - out.position;
    const float n = Length(to);
    if (n > 0.01f) {
      look.yaw = std::atan2(-to.x, -to.z);
      look.pitch = std::asin(std::clamp(to.y / n, -1.f, 1.f));
    }
  } else {
    // Yaw and pitch follow the shortest turn as smooth curves, so the camera does not stop at each key.
    const auto near_to = [](float v, float to) { return v + std::round((to - v) / (2 * kPi)) * 2 * kPi; };
    const float yb = b.angles.yaw, ya = near_to(a.angles.yaw, yb), yc = near_to(c.angles.yaw, yb), yd = near_to(d.angles.yaw, yc);
    if (t <= 0) look = b.angles;
    else if (b.ease == Ease::Linear) look = {yb + (yc - yb) * t, b.angles.pitch + (c.angles.pitch - b.angles.pitch) * t, 0};
    else look = {Curve(ya, yb, yc, yd, a.time, b.time, c.time, d.time, t, false),
                 Curve(a.angles.pitch, b.angles.pitch, c.angles.pitch, d.angles.pitch, a.time, b.time, c.time, d.time, t, false), 0};
  }
  look.roll = roll;
  out.focus = b.focus, out.focus_next = c.focus, out.focus_share = b.ease == Ease::Smooth ? t * t * (3 - 2 * t) : t;
  out.basis = ToBasis(look);
  return true;
}

std::string Path::Save() const {
  std::ostringstream out;
  out.precision(9);
  out << "project8-dolly-path 1\n";
  out << "aim " << (state_.rules.aim == Aim::LookAt ? "lookat" : "free") << "\nframe " << (state_.rules.frame == Frame::Follow ? "follow" : "world") << '\n';
  out << "look " << state_.rules.look_offset.x << ' ' << state_.rules.look_offset.y << ' ' << state_.rules.look_offset.z << '\n';
  for (const Key& k : state_.keys)
    out << "key " << k.time << ' ' << k.position.x << ' ' << k.position.y << ' ' << k.position.z << ' ' << k.angles.yaw << ' ' << k.angles.pitch << ' '
        << k.angles.roll << ' ' << k.fov << ' ' << kEaseNames[static_cast<int>(k.ease)] << ' ' << k.focus << '\n';
  return out.str();
}

// A key somewhere else than in a level comes from a damaged file.
static bool Near(const Vec3& at) { return std::fabs(at.x) < 1e6f && std::fabs(at.y) < 1e6f && std::fabs(at.z) < 1e6f; }

bool Path::Load(const std::string& text, std::string& problem) {
  std::istringstream in(text);
  std::string line, word;
  int number = 1;
  if (!std::getline(in, line) || line.substr(0, line.find('\r')) != "project8-dolly-path 1") {
    problem = "This is not a Dolly camera path, or it is from a newer version.";
    return false;
  }
  Path next;
  while (std::getline(in, line)) {
    ++number;
    std::istringstream row(line);
    if (!(row >> word)) continue;
    bool ok = true;
    if (word == "aim") {
      ok = static_cast<bool>(row >> word) && (word == "lookat" || word == "free");
      next.state_.rules.aim = word == "lookat" ? Aim::LookAt : Aim::Free;
    } else if (word == "frame") {
      ok = static_cast<bool>(row >> word) && (word == "follow" || word == "world");
      next.state_.rules.frame = word == "follow" ? Frame::Follow : Frame::World;
    } else if (word == "look") {
      ok = static_cast<bool>(row >> next.state_.rules.look_offset.x >> next.state_.rules.look_offset.y >> next.state_.rules.look_offset.z);
    } else if (word == "key") {
      Key k;
      ok = static_cast<bool>(row >> k.time >> k.position.x >> k.position.y >> k.position.z >> k.angles.yaw >> k.angles.pitch >> k.angles.roll >> k.fov >> word);
      const auto* name = std::find(std::begin(kEaseNames), std::end(kEaseNames), word);
      ok = ok && name != std::end(kEaseNames) && k.fov > 1 && k.fov < 170 && k.time >= 0 && k.time <= kLongest && Near(k.position) && (next.state_.keys.empty() || k.time > next.state_.keys.back().time);
      if (ok) {
        k.ease = static_cast<Ease>(name - std::begin(kEaseNames));
        if (!(row >> k.focus) || !(k.focus >= 0 && k.focus < 10000)) k.focus = 0;  // older paths have none
        next.state_.keys.push_back(k);
      }
    } else {
      ok = false;
    }
    if (!ok) {
      problem = "Line " + std::to_string(number) + " of the camera path could not be read.";
      return false;
    }
  }
  Remember();
  state_ = std::move(next.state_);
  return true;
}
}  // namespace dolly
