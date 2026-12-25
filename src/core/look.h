#pragma once
// How the filmed picture looks: focus, colour, and what a lens and film add.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace dolly {
// What Dolly changes about the world itself. With everything at its usual value the game's own world is left alone.
struct World {
  float sun_turn = 0, sun_height = 0;    // degrees added to where the sun stands
  float sun_light = 0, sun_warmth = 0;   // stops; colder or warmer
  float sky_light = 0, sky_warmth = 0;   // the same, for the light that comes from everywhere
  float fog = 0;                         // 0 or 1, on top of the game's own
  float fog_distance = 120, fog_strength = 0.6f, fog_colour[3] = {0.72f, 0.78f, 0.84f};
  float no_people = 0, no_cars = 0, no_skater = 0;
  bool operator==(const World&) const = default;
};
struct Look {
  bool on = true;             // off shows the game's own picture, to compare
  bool focus = false;         // depth of field
  bool on_skater = true;      // or at a distance
  std::string lut;            // the name of a .cube file, or nothing
  // Every number, by the name it is saved under. All colour is 0 when it changes nothing.
  float distance = 5;         // metres
  float aperture = 1.4f;      // f-number: small numbers blur more
  float zone = 0;             // metres before and behind that stay sharp as well
  float front = 1, back = 1;  // how much of the blur what is nearer and what is further away get
  float shape = 0;            // of the blurred lights: 0 round, 1 six blades, 2 tall, 3 a ring
  float lights = 0;           // makes bright spots stand out in the blur
  float exposure = 0;         // stops
  float contrast = 0, saturation = 0, temperature = 0, tint = 0;
  float lift[4] = {}, gamma[4] = {}, gain[4] = {};  // red, green, blue, all
  float lut_amount = 1, vignette = 0, grain = 0, bloom = 0;
  float bloom_size = 0, bloom_from = 0, bloom_warmth = 0;  // how far it reaches; how bright a thing has to be; its colour
  float halation = 0;         // the red edge film gives to bright lights
  float rays = 0, rays_length = 0.5f;  // of the sun, past what stands before the sky
  float clarity = 0;          // what sets a place apart from its surroundings
  float vibrance = 0;         // saturation, most of all where there is little
  float split = 0;            // cold shadows against warm highlights, or the other way round
  float fringe = 0, bend = 0; // of a lens: colours that part, and lines that bend
  float vignette_size = 0, grain_size = 0;
  float bars = 0;             // the film's shape, 2.39 for scope; 0 fills the screen
  World world;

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
