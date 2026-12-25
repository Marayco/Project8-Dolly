#include "core/look.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <sstream>

namespace dolly {
namespace {
struct Entry {
  LookField field;
  std::size_t at;
};
#define AT(member) offsetof(Look, member)
const Entry kEntries[] = {
    {{"distance", 0.3f, 200, 5}, AT(distance)}, {{"aperture", 0.1f, 22, 1.4f}, AT(aperture)}, {{"focus.zone", 0, 50, 0}, AT(zone)}, {{"focus.front", 0, 2, 1}, AT(front)}, {{"focus.back", 0, 2, 1}, AT(back)},
    {{"focus.shape", 0, 3, 0}, AT(shape)}, {{"focus.lights", 0, 1, 0}, AT(lights)}, {{"exposure", -4, 4, 0}, AT(exposure)}, {{"contrast", -1, 1, 0}, AT(contrast)},
    {{"saturation", -1, 1, 0}, AT(saturation)}, {{"temperature", -1, 1, 0}, AT(temperature)}, {{"tint", -1, 1, 0}, AT(tint)},
    {{"lift.red", -1, 1, 0}, AT(lift[0])}, {{"lift.green", -1, 1, 0}, AT(lift[1])}, {{"lift.blue", -1, 1, 0}, AT(lift[2])}, {{"lift.all", -1, 1, 0}, AT(lift[3])},
    {{"gamma.red", -1, 1, 0}, AT(gamma[0])}, {{"gamma.green", -1, 1, 0}, AT(gamma[1])}, {{"gamma.blue", -1, 1, 0}, AT(gamma[2])}, {{"gamma.all", -1, 1, 0}, AT(gamma[3])},
    {{"gain.red", -1, 1, 0}, AT(gain[0])}, {{"gain.green", -1, 1, 0}, AT(gain[1])}, {{"gain.blue", -1, 1, 0}, AT(gain[2])}, {{"gain.all", -1, 1, 0}, AT(gain[3])},
    {{"lut.amount", 0, 1, 1}, AT(lut_amount)}, {{"vignette", 0, 1, 0}, AT(vignette)}, {{"grain", 0, 1, 0}, AT(grain)}, {{"bloom", 0, 1, 0}, AT(bloom)}, {{"bars", 0, 4, 0}, AT(bars)},
    {{"bloom.size", 0, 1, 0}, AT(bloom_size)}, {{"bloom.from", -1, 1, 0}, AT(bloom_from)}, {{"bloom.warmth", -1, 1, 0}, AT(bloom_warmth)}, {{"halation", 0, 1, 0}, AT(halation)},
    {{"rays", 0, 1, 0}, AT(rays)}, {{"rays.length", 0, 1, 0.5f}, AT(rays_length)}, {{"clarity", -1, 1, 0}, AT(clarity)}, {{"vibrance", -1, 1, 0}, AT(vibrance)}, {{"split", -1, 1, 0}, AT(split)},
    {{"fringe", 0, 1, 0}, AT(fringe)}, {{"bend", -1, 1, 0}, AT(bend)}, {{"vignette.size", -1, 1, 0}, AT(vignette_size)}, {{"grain.size", 0, 1, 0}, AT(grain_size)},
    {{"sun.turn", -180, 180, 0}, AT(world.sun_turn)}, {{"sun.height", -90, 90, 0}, AT(world.sun_height)}, {{"sun.light", -4, 4, 0}, AT(world.sun_light)}, {{"sun.warmth", -1, 1, 0}, AT(world.sun_warmth)},
    {{"sky.light", -4, 4, 0}, AT(world.sky_light)}, {{"sky.warmth", -1, 1, 0}, AT(world.sky_warmth)},
    {{"fog", 0, 1, 0}, AT(world.fog)}, {{"fog.distance", 2, 1000, 120}, AT(world.fog_distance)}, {{"fog.strength", 0, 1, 0.6f}, AT(world.fog_strength)},
    {{"fog.red", 0, 1, 0.72f}, AT(world.fog_colour[0])}, {{"fog.green", 0, 1, 0.78f}, AT(world.fog_colour[1])}, {{"fog.blue", 0, 1, 0.84f}, AT(world.fog_colour[2])},
    {{"no.people", 0, 1, 0}, AT(world.no_people)}, {{"no.cars", 0, 1, 0}, AT(world.no_cars)}, {{"no.skater", 0, 1, 0}, AT(world.no_skater)}};
#undef AT
float& At(Look& look, const Entry& e) { return *reinterpret_cast<float*>(reinterpret_cast<char*>(&look) + e.at); }
}  // namespace

const std::vector<LookField>& LookFields() {
  static const std::vector<LookField> fields = [] {
    std::vector<LookField> out;
    for (const Entry& e : kEntries) out.push_back(e.field);
    return out;
  }();
  return fields;
}

float* Find(Look& look, std::string_view name, LookField* field) {
  for (const Entry& e : kEntries)
    if (name == e.field.name) {
      if (field) *field = e.field;
      return &At(look, e);
    }
  return nullptr;
}

bool Look::Grades() const {
  Look plain;
  plain.world = world;
  plain.on = on, plain.focus = focus, plain.on_skater = on_skater, plain.distance = distance, plain.aperture = aperture;
  plain.zone = zone, plain.front = front, plain.back = back, plain.shape = shape, plain.lights = lights;
  if (lut.empty() || lut_amount == 0) plain.lut = lut, plain.lut_amount = lut_amount;
  return !(plain == *this);
}

std::string Look::Save() const {
  std::ostringstream out;
  out.precision(6);
  out << "project8-dolly-look 1\non " << on << "\nfocus " << focus << "\nskater " << on_skater << '\n';
  if (!lut.empty()) out << "lut " << lut << '\n';
  Look self = *this;
  for (const Entry& e : kEntries)
    if (const float v = At(self, e); v != e.field.usual) out << e.field.name << ' ' << v << '\n';
  return out.str();
}

bool Look::Load(const std::string& text, std::string& problem) {
  std::istringstream in(text);
  std::string line, word;
  int number = 1;
  if (std::getline(in, line); line.substr(0, line.find('\r')) != "project8-dolly-look 1") {
    problem = "This is not a Dolly look, or it is from a newer version.";
    return false;
  }
  Look next;
  while (std::getline(in, line)) {
    ++number;
    std::istringstream row(line);
    if (!(row >> word)) continue;
    bool ok = true;
    if (word == "on") ok = static_cast<bool>(row >> next.on);
    else if (word == "focus") ok = static_cast<bool>(row >> next.focus);
    else if (word == "skater") ok = static_cast<bool>(row >> next.on_skater);
    else if (word == "lut") ok = static_cast<bool>(std::getline(row >> std::ws, next.lut)), next.lut = next.lut.substr(0, next.lut.find('\r'));
    else {
      LookField field;
      float* at = Find(next, word, &field);
      float v = 0;
      ok = at && row >> v && std::isfinite(v);
      if (ok) *at = std::clamp(v, field.low, field.high);
    }
    if (!ok) {
      problem = "Line " + std::to_string(number) + " of the look could not be read.";
      return false;
    }
  }
  *this = next;
  return true;
}

bool Lut::Load(const std::string& text, std::string& problem) {
  std::istringstream in(text);
  std::string line;
  Lut next;
  float low[3] = {0, 0, 0}, high[3] = {1, 1, 1};
  const auto fail = [&](const char* why) { return problem = why, false; };
  while (std::getline(in, line)) {
    std::istringstream row(line);
    std::string word;
    if (!(row >> word) || word[0] == '#') continue;
    if (word == "TITLE") continue;
    if (word == "LUT_1D_SIZE") return fail("This .cube file is a one-dimensional table. Dolly reads three-dimensional ones.");
    if (word == "LUT_3D_SIZE") {
      if (!(row >> next.size) || next.size < 2 || next.size > 129) return fail("The .cube file has a size Dolly cannot use.");
      next.values.reserve(static_cast<std::size_t>(next.size) * next.size * next.size * 3);
    } else if (word == "DOMAIN_MIN") {
      row >> low[0] >> low[1] >> low[2];
    } else if (word == "DOMAIN_MAX") {
      row >> high[0] >> high[1] >> high[2];
    } else if (std::isdigit(static_cast<unsigned char>(word[0])) || word[0] == '-' || word[0] == '+' || word[0] == '.') {
      std::istringstream numbers(line);
      float v[3];
      if (!next.size || !(numbers >> v[0] >> v[1] >> v[2])) return fail("The .cube file could not be read.");
      for (const float x : v) next.values.push_back(std::isfinite(x) ? std::clamp(x, 0.f, 1.f) : 0.f);
      if (next.values.size() > static_cast<std::size_t>(next.size) * next.size * next.size * 3) return fail("The .cube file has more colours than it says.");
    }  // other words are notes from the program that made it
  }
  if (!next.size || next.values.size() != static_cast<std::size_t>(next.size) * next.size * next.size * 3) return fail("The .cube file is not complete.");
  if (low[0] != 0 || low[1] != 0 || low[2] != 0 || high[0] != 1 || high[1] != 1 || high[2] != 1) return fail("The .cube file is for colours outside the usual range.");
  *this = std::move(next);
  return true;
}
}  // namespace dolly
