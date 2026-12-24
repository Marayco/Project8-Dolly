#pragma once
// How well the game is drawn, apart from any look: it stays the same from film to film.
#include <string>
#include <utility>

namespace dolly {
struct Quality {
  float size = 100;    // percent of the window the game draws at, before it is made to fit
  float textures = 0;  // 1: sharp at a slant as well
  float detail = 1;    // how many times further away small things are still drawn
  float shade = 0;     // in corners and where things touch, 0 to 1
  float crisp = 0;     // sharpening, 0 to 1
  float shadows = 1;   // how many times finer the sun's shadows are: 1, 2 or 4
  bool operator==(const Quality&) const = default;
  std::string Save() const;
  void Load(const std::string& text);  // what it does not know, or what makes no sense, is left out
  bool Set(const std::string& name, float value);
};
struct Preset {
  const char *id, *title;
  Quality quality;
};
inline constexpr int kPresets = 3;
extern const Preset kPreset[kPresets];
int PresetOf(const Quality& q);  // or -1
// The size to draw at for a window, in the window's shape and no larger than the game can.
std::pair<int, int> DrawnSize(int width, int height, float percent);
}  // namespace dolly
