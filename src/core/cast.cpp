#include "core/cast.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/path.h"

namespace dolly {
namespace {
// A pose is its first part in full, then a byte that says how the bones are kept: 1 is a turn and a place in 14 bytes each, 0
// is in full, for the few that are stretched or far out.
constexpr float kPlace = 32767 / 8.f;  // metres from the middle of the body
constexpr std::size_t kSmall = 14;

bool Fits(const Matrix& m) {
  const Vec3 x{m.m[0], m.m[1], m.m[2]}, y{m.m[3], m.m[4], m.m[5]}, z{m.m[6], m.m[7], m.m[8]};
  const auto one = [](float v) { return std::fabs(v - 1) < 0.002f; };
  return one(Dot(x, x)) && one(Dot(y, y)) && one(Dot(z, z)) && one(Dot(Cross(x, y), z)) && std::fabs(m.m[9]) < 7.9f && std::fabs(m.m[10]) < 7.9f && std::fabs(m.m[11]) < 7.9f;
}
std::int16_t Whole(float v) { return static_cast<std::int16_t>(std::lround(std::clamp(v, -32767.f, 32767.f))); }

void Pack(const Matrix* parts, std::size_t bones, std::vector<std::uint8_t>& out) {
  const auto put = [&](const void* from, std::size_t n) { out.insert(out.end(), static_cast<const std::uint8_t*>(from), static_cast<const std::uint8_t*>(from) + n); };
  put(parts, sizeof(Matrix));
  const bool small = std::all_of(parts + 1, parts + 1 + bones, Fits);
  out.push_back(small);
  if (!small) return put(parts + 1, bones * sizeof(Matrix));
  for (std::size_t i = 1; i <= bones; ++i) {
    const float* m = parts[i].m;
    const Quat q = ToQuat({{m[0], m[1], m[2]}, {m[3], m[4], m[5]}, {m[6], m[7], m[8]}});
    const std::int16_t v[7] = {Whole(q.x * 32767), Whole(q.y * 32767), Whole(q.z * 32767), Whole(q.w * 32767), Whole(m[9] * kPlace), Whole(m[10] * kPlace), Whole(m[11] * kPlace)};
    put(v, sizeof v);
  }
}
}  // namespace

std::size_t Cast::bytes() const {
  std::size_t all = 0;
  for (const Track& t : tracks_) all += t.data.size() + t.samples.size() * sizeof(Sample);
  return all;
}

std::size_t Cast::Enter(const Actor& actor) {
  tracks_.push_back({actor, {}, {}});
  return tracks_.size() - 1;
}

void Cast::Add(std::size_t i, double time, const Matrix* parts) {
  Track& t = tracks_[i];
  const float at = static_cast<float>(time);
  if (!t.samples.empty() && at <= t.samples.back().time) return;
  // One number that is none would make the whole file unreadable.
  if (!std::all_of(parts, parts + t.actor.bones + 1, Finite)) return;
  static std::vector<std::uint8_t> pose;
  pose.clear();
  Pack(parts, t.actor.bones, pose);
  if (!t.samples.empty() && t.samples.back().at != kAway && t.data.size() - t.samples.back().at == pose.size() && !std::memcmp(&t.data[t.samples.back().at], pose.data(), pose.size())) {
    StandStill(t.samples, at);
    return;
  }
  t.samples.push_back({at, static_cast<std::uint32_t>(t.data.size())});
  t.data.insert(t.data.end(), pose.begin(), pose.end());
}

// Six samples say so as well as a hundred: three where it began and three where it ends, so that the curve past the frames
// around those does not know that there is a gap between them.
void Cast::StandStill(std::vector<Sample>& to, float at) {
  const std::size_t n = to.size();
  if (n >= 6 && to[n - 6].at == to[n - 1].at) to[n - 3].time = to[n - 2].time, to[n - 2].time = to[n - 1].time, to[n - 1].time = at;
  else to.push_back({at, to.back().at});
}

void Cast::Away(std::size_t i, double time) {
  Track& t = tracks_[i];
  const float at = static_cast<float>(time);
  if (t.samples.empty() || t.samples.back().at == kAway) return;
  t.samples.push_back({std::max(at, std::nextafter(t.samples.back().time, 1e9f)), kAway});
}

bool Cast::Unpack(const Track& t, std::uint32_t at, std::vector<Matrix>& out) {
  const std::size_t bones = t.actor.bones;
  if (at > t.data.size() || t.data.size() - at < sizeof(Matrix) + 1) return false;
  const std::uint8_t* p = &t.data[at];
  const bool small = p[sizeof(Matrix)] != 0;
  if (t.data.size() - at < sizeof(Matrix) + 1 + bones * (small ? kSmall : sizeof(Matrix))) return false;
  out.resize(bones + 1);
  std::memcpy(out.data(), p, sizeof(Matrix));
  p += sizeof(Matrix) + 1;
  if (!small) return std::memcpy(out.data() + 1, p, bones * sizeof(Matrix)), true;
  for (std::size_t i = 1; i <= bones; ++i, p += kSmall) {
    std::int16_t v[7];
    std::memcpy(v, p, sizeof v);
    const Basis b = ToBasis(Quat{v[0] / 32767.f, v[1] / 32767.f, v[2] / 32767.f, v[3] / 32767.f});
    out[i] = {{b.right.x, b.right.y, b.right.z, b.up.x, b.up.y, b.up.z, b.back.x, b.back.y, b.back.z, v[4] / kPlace, v[5] / kPlace, v[6] / kPlace}};
  }
  return true;
}

bool Cast::At(std::size_t i, double time, std::vector<Matrix>& out) const {
  const Track& t = tracks_[i];
  const float at = static_cast<float>(time);
  const auto after = std::upper_bound(t.samples.begin(), t.samples.end(), at, [](float v, const Sample& s) { return v < s.time; });
  if (after == t.samples.begin()) return false;
  auto first = after - 1, last = after;
  if (first->at == kAway) return false;
  // The curve may be as far as a frame behind the time, and it needs one more on both sides.
  for (int k = 0; k < 3 && first != t.samples.begin() && first[-1].at != kAway; ++k) --first;
  for (int k = 0; k < 3 && last != t.samples.end() && last->at != kAway; ++k) ++last;
  const auto n = static_cast<std::size_t>(last - first);
  const Moment now = Find(time, n, [&](std::size_t k) { return static_cast<double>(first[k].time); });
  const Sample* four[4] = {};
  for (std::size_t k = 0; k < 4; ++k)
    if (now.frame + k >= 1 && now.frame + k <= n) four[k] = &first[now.frame + k - 1];
  const auto still = [&](const Sample* s) { return !s || s->at == four[1]->at; };
  if (std::all_of(std::begin(four), std::end(four), still)) return Unpack(t, four[1]->at, out);
  static std::vector<Matrix> poses[4];
  Still frames[4];
  for (int k = 0; k < 4; ++k)
    if (four[k] && Unpack(t, four[k]->at, poses[k])) frames[k] = {poses[k].data(), poses[k][0], four[k]->time};
  if (!frames[1].parts || !frames[2].parts) return Unpack(t, four[1]->at, out);
  out.resize(t.actor.bones + 1);
  SmoothBody(frames, out.size(), now.t, nullptr, out.data());
  return true;
}

void Cast::Save(std::string& out) const {
  const auto put = [&](const void* from, std::size_t n) { out.append(static_cast<const char*>(from), n); };
  const auto number = [&](std::size_t v) { const auto n = static_cast<std::uint32_t>(v); put(&n, 4); };
  number(tracks_.size());
  for (const Track& t : tracks_) {
    for (const std::uint32_t v : {t.actor.name, t.actor.kind, t.actor.look, t.actor.skeleton, t.actor.bones, static_cast<std::uint32_t>(t.actor.role)}) number(v);
    number(t.samples.size()), number(t.data.size());
    put(t.samples.data(), t.samples.size() * sizeof(Sample)), put(t.data.data(), t.data.size());
  }
}

bool Cast::Load(const char* data, std::size_t size) {
  const auto get = [&](void* to, std::size_t n) {
    if (size < n) return false;
    if (n) std::memcpy(to, data, n);
    data += n, size -= n;
    return true;
  };
  std::uint32_t count = 0;
  if (!get(&count, 4) || count > 65536) return false;
  std::vector<Track> tracks;
  for (std::uint32_t i = 0; i < count; ++i) {
    std::uint32_t v[8];
    if (!get(v, sizeof v) || v[4] > 512 || v[5] > static_cast<std::uint32_t>(Role::LooseBoard) || v[6] > size / sizeof(Sample) || v[7] > size) return false;
    Track t{{v[0], v[1], v[2], v[3], v[4], static_cast<Role>(v[5])}, std::vector<Sample>(v[6]), std::vector<std::uint8_t>(v[7])};
    if (!get(t.samples.data(), v[6] * sizeof(Sample)) || !get(t.data.data(), v[7])) return false;
    std::vector<Matrix> pose;
    for (std::size_t k = 0; k < t.samples.size(); ++k) {
      if (!std::isfinite(t.samples[k].time) || (k && t.samples[k].time <= t.samples[k - 1].time)) return false;
      if (t.samples[k].at == kAway || (k && t.samples[k].at == t.samples[k - 1].at)) continue;
      if (!Unpack(t, t.samples[k].at, pose)) return false;
      for (const Matrix& m : pose)
        for (const float f : m.m)
          if (!std::isfinite(f)) return false;
    }
    // Takes from before have two samples for standing still.
    std::vector<Sample> samples;
    for (const Sample& s : t.samples) {
      constexpr float kFrame = 1 / 60.f;
      if (!samples.empty() && s.at != kAway && s.at == samples.back().at && s.time - samples.back().time > 6 * kFrame)
        for (const float time : {samples.back().time + kFrame, samples.back().time + 2 * kFrame, s.time - 2 * kFrame, s.time - kFrame}) samples.push_back({time, s.at});
      samples.push_back(s);
    }
    t.samples = std::move(samples);
    tracks.push_back(std::move(t));
  }
  if (size) return false;
  tracks_ = std::move(tracks);
  return true;
}
}  // namespace dolly
