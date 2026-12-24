#pragma once
// How the filmed picture looks: focus, colour, and what a lens and film add.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace dolly {
struct Look {
  bool on = true;             // off shows the game's own picture, to compare
  bool focus = false;         // depth of field
  bool on_skater = true;      // or at a distance
  std::string lut;            // the name of a .cube file, or nothing
  // Every number, by the name it is saved under. All colour is 0 when it changes nothing.
  float distance = 5;         // metres
  float aperture = 1.4f;      // f-number: small numbers blur more
  float exposure = 0;         // stops
  float contrast = 0, saturation = 0, temperature = 0, tint = 0;
  float lift[4] = {}, gamma[4] = {}, gain[4] = {};  // red, green, blue, all
  float lut_amount = 1, vignette = 0, grain = 0, bloom = 0;
  float bars = 0;             // the film's shape, 2.39 for scope; 0 fills the screen

  bool Grades() const;        // changes any colour at all
  std::string Save() const;
  bool Load(const std::string& text, std::string& problem);  // leaves the look alone when it fails
  bool operator==(const Look&) const = default;
};
struct LookField {
  const char* name;
  float low, high, usual;
};
const std::vector<LookField>& LookFields();
float* Find(Look& look, std::string_view name, LookField* field = nullptr);  // null for an unknown name

// A colour lookup table from a .cube file.
struct Lut {
  int size = 0;
  std::vector<float> values;  // red runs fastest, then green, then blue; three numbers each
  bool Load(const std::string& text, std::string& problem);
};
}  // namespace dolly
