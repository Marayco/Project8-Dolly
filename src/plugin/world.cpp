#include "plugin/world.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "core/math.h"
#include "plugin/crowd.h"
#include "plugin/director.h"
#include "plugin/guest.h"
#include "plugin/skater.h"

namespace dolly::world {
namespace {
constexpr std::uint32_t kLights = 0x82778F20;       // a list of {light, name}, then how many
constexpr std::uint32_t kLightsChanged = 0x82778E9C, kDrawCount = 0x827FB100;
constexpr std::uint32_t kShadowDirection = 0x82778EF0;
constexpr std::uint32_t kLightData = 0x30, kColour = 0x00, kDirection = 0x20, kKind = 0x58, kSun = 1;  // the other kinds light from everywhere
constexpr std::uint32_t kHide = 0x8221E5D8;

// A few numbers in the game that Dolly changes. When the game writes its own there, those are what to go back to.
struct Place {
  std::uint32_t at = 0;
  int count = 0;
  float own[4] = {}, put[4] = {};
  bool seen = false;
};
std::vector<Place> g_places;

const float* Own(std::uint32_t at, int count) {
  float now[4];
  if (!guest::ReadFloats(at, now, count)) return nullptr;
  auto p = std::find_if(g_places.begin(), g_places.end(), [&](const Place& p) { return p.at == at; });
  if (p == g_places.end()) p = g_places.insert(p, {at, count}), std::copy_n(now, count, p->own);
  else if (!std::equal(now, now + count, p->put)) std::copy_n(now, count, p->own);
  std::copy_n(now, count, p->put);
  p->seen = true;
  return p->own;
}
// True when that changed anything.
bool Put(std::uint32_t at, const float* value) {
  const auto p = std::find_if(g_places.begin(), g_places.end(), [&](const Place& p) { return p.at == at; });
  if (p == g_places.end() || std::equal(value, value + p->count, p->put) || !guest::WriteFloats(at, value, p->count)) return false;
  // As the game keeps it, so that it is known again.
  return guest::ReadFloats(at, p->put, p->count);
}

void Turned(const float* from, const World& w, float* out) {
  const Vec3 d{from[0], from[1], from[2]};
  const float length = std::sqrt(Dot(d, d));
  std::copy_n(from, 4, out);
  if (length < 1e-6f) return;
  const float around = std::atan2(d.x, d.z) + w.sun_turn * kPi / 180;
  const float up = std::clamp(std::asin(std::clamp(d.y / length, -1.f, 1.f)) + (d.y < 0 ? -1 : 1) * w.sun_height * kPi / 180, -1.55f, 1.55f);
  out[0] = std::sin(around) * std::cos(up) * length, out[1] = std::sin(up) * length, out[2] = std::cos(around) * std::cos(up) * length;
}

void Lights(const World& w) {
  static bool ours = false;
  const bool turn = w.sun_turn != 0 || w.sun_height != 0, tint = w.sun_light != 0 || w.sun_warmth != 0 || w.sky_light != 0 || w.sky_warmth != 0;
  if (!turn && !tint && !ours) return;
  for (Place& p : g_places) p.seen = false;
  std::uint32_t list = 0, count = 0, draw = 0;
  guest::ReadU32(kLights, list), guest::ReadU32(kLights + 4, count);
  const auto scale = [](float light, float warmth) { return std::array{std::exp2(light + warmth * 0.45f), std::exp2(light), std::exp2(light - warmth * 0.6f), 1.f}; };
  const auto sun = scale(w.sun_light, w.sun_warmth), sky = scale(w.sky_light, w.sky_warmth);
  bool changed = false;
  float next[4];
  for (std::uint32_t i = 0; i < std::min(count, 2000u); ++i) {
    std::uint32_t one = 0, data = 0, kind = 0;
    if (!guest::ReadU32(list + i * 8, one) || !guest::ReadU32(one + kLightData, data) || !guest::ReadU32(data + kKind, kind)) break;
    if (const float* own = Own(data + kColour, 4)) {
      for (int c = 0; c < 4; ++c) next[c] = own[c] * (kind == kSun ? sun : sky)[c];
      changed |= Put(data + kColour, next);
    }
    if (kind != kSun) continue;
    if (const float* own = Own(data + kDirection, 4)) Turned(own, w, next), changed |= Put(data + kDirection, turn ? next : own);
  }
  if (const float* own = Own(kShadowDirection, 4)) Turned(own, w, next), changed |= Put(kShadowDirection, turn ? next : own);
  std::erase_if(g_places, [](const Place& p) { return !p.seen; });
  // What each thing is lit by is worked out again when this number moves.
  if (changed && guest::ReadU32(kDrawCount, draw)) guest::WriteU32(kLightsChanged, draw);
  ours = turn || tint;
  if (!ours) g_places.clear();
}

// Hides some of what is here, and later shows only those Dolly hid.
struct Crowd {
  std::vector<std::uint32_t> hidden;
  bool patient = false;  // finding nobody means that they cannot be found just now
};
template <class Here>
void Hide(PPCContext& ctx, Crowd& crowd, bool hide, bool leave, const Here& find) {
  if (!hide && crowd.hidden.empty()) return;
  const std::vector<std::uint32_t> here = find();
  if (here.empty() && crowd.patient) return;
  for (const std::uint32_t object : here) {
    std::uint32_t flags = 0;
    if (!guest::ReadU32(object + 0x134, flags)) continue;
    const auto known = std::find(crowd.hidden.begin(), crowd.hidden.end(), object);
    if (hide && !(flags & 4)) {
      guest::Call(ctx, kHide, {object, 1});
      if (known == crowd.hidden.end()) crowd.hidden.push_back(object);
    } else if (!hide && !leave && known != crowd.hidden.end() && (flags & 4)) {
      guest::Call(ctx, kHide, {object, 0});
    }
  }
  if (!hide) crowd.hidden.clear();
  else std::erase_if(crowd.hidden, [&](std::uint32_t o) { return std::find(here.begin(), here.end(), o) == here.end(); });
}
Crowd g_people, g_cars, g_skater{{}, true};
}  // namespace

bool Sun(Vec3& to) {
  float d[4];
  if (!guest::ReadFloats(kShadowDirection, d, 4)) return false;
  to = {d[0], d[1], d[2]};
  const float length = Length(to);
  if (!(length > 1e-3f)) return false;
  // Which way it points is told by the game's own, whose sun is up. Dolly's may have set.
  const auto own = std::find_if(g_places.begin(), g_places.end(), [](const Place& p) { return p.at == kShadowDirection; });
  to = to * (((own == g_places.end() ? to.y : own->own[1]) < 0 ? -1 : 1) / length);
  return to.y > 0;
}

bool Hides(std::uint32_t object) {
  for (const Crowd* c : {&g_people, &g_cars, &g_skater})
    if (std::find(c->hidden.begin(), c->hidden.end(), object) != c->hidden.end()) return true;
  return false;
}

void Frame(PPCContext& ctx, const World& w) {
  Lights(w);
  const bool playing = crowd::Playing();
  Hide(ctx, g_people, w.no_people != 0, playing, [&] { return crowd::People(ctx); });
  Hide(ctx, g_cars, w.no_cars != 0, playing, [&] { return crowd::Cars(ctx); });
  Hide(ctx, g_skater, w.no_skater != 0, false, [&] {
    Vec3 ignored;
    director::SkaterAt(ctx, ignored);  // finds the skater again after a change of level
    return skater::Objects();
  });
}
}  // namespace dolly::world
