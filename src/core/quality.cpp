#include "core/quality.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace dolly {
const Preset kPreset[kPresets] = {
    {"game", "Game's own", {}},
    {"high", "High", {100, 1, 2, 0.9f, 0.6f, 2, 0.3f, 0.5f, 1}},
    {"best", "Best", {150, 1, 3, 1, 0.7f, 4, 0.4f, 0.7f, 1}},
    {"extreme", "Extreme", {200, 2, 8, 1, 0.8f, 4, 0.5f, 1, 1}},
};
int PresetOf(const Quality& q) {
  for (int i = 0; i < kPresets; ++i)
    if (kPreset[i].quality == q) return i;
  return -1;
}

bool Quality::Set(const std::string& name, float value) {
  if (!std::isfinite(value)) return false;
  if (name == "size") size = std::clamp(std::round(value), 50.f, 200.f);
  else if (name == "textures") textures = std::clamp(std::round(value), 0.f, 2.f);
  else if (name == "detail") detail = std::clamp(value, 1.f, 8.f);
  else if (name == "shade") shade = std::clamp(value, 0.f, 1.f);
  else if (name == "bounce") bounce = std::clamp(value, 0.f, 1.f);
  else if (name == "clean") clean = std::clamp(value, 0.f, 1.f);
  else if (name == "smooth") smooth = value != 0 ? 1.f : 0.f;
  else if (name == "crisp") crisp = std::clamp(value, 0.f, 1.f);
  else if (name == "shadows") shadows = value < 1.5f ? 1.f : value < 3 ? 2.f : 4.f;
  else return false;
  return true;
}
std::string Quality::Save() const {
  char text[320];
  std::snprintf(text, sizeof text, "size %g\ntextures %g\ndetail %g\nshade %g\ncrisp %g\nshadows %g\nbounce %g\nclean %g\nsmooth %g\n", size, textures, detail, shade, crisp, shadows, bounce, clean, smooth);
  return text;
}
void Quality::Load(const std::string& text) {
  std::istringstream lines(text);
  for (std::string line, name; std::getline(lines, line);) {
    std::istringstream in(line);
    if (float value = 0; in >> name >> value) Set(name, value);
  }
}

std::pair<int, int> DrawnSize(int width, int height, float percent) {
  if (width <= 0 || height <= 0) return {0, 0};
  constexpr float kMost = 4096;  // the game goes no further
  const float times = std::min({percent / 100, kMost / width, kMost / height});
  return {static_cast<int>(std::lround(width * times)), static_cast<int>(std::lround(height * times))};
}
}  // namespace dolly
