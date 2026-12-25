#include "core/stock.h"

#include <algorithm>
#include <cmath>

namespace dolly {
namespace {
struct Colour {
  float r, g, b;
};
Colour operator+(Colour a, Colour b) { return {a.r + b.r, a.g + b.g, a.b + b.b}; }
Colour operator*(Colour a, float k) { return {a.r * k, a.g * k, a.b * k}; }
float Bright(Colour c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; }
float Mix(float a, float b, float t) { return a + (b - a) * t; }
Colour Mix(Colour a, Colour b, float t) { return a * (1 - t) + b * t; }
Colour Grey(float v) { return {v, v, v}; }
Colour Saturate(Colour c, float k) { return Mix(Grey(Bright(c)), c, k); }
float Step(float a, float b, float v) {
  const float t = std::clamp((v - a) / (b - a), 0.f, 1.f);
  return t * t * (3 - 2 * t);
}
// Steeper in the middle and flat at both ends, as film is. How: 0 leaves it alone.
float Curve(float v, float how) {
  v = std::clamp(v, 0.f, 1.f);
  return Mix(v, v * v * (3 - 2 * v), how);
}
Colour Curve(Colour c, float how) { return {Curve(c.r, how), Curve(c.g, how), Curve(c.b, how)}; }
// Blacks and whites that are not quite so.
Colour Between(Colour c, Colour low, Colour high) { return {Mix(low.r, high.r, c.r), Mix(low.g, high.g, c.g), Mix(low.b, high.b, c.b)}; }
// A colour for the shadows and one for the highlights, with black and white left alone.
Colour Split(Colour c, Colour low, Colour high) {
  const float v = std::clamp(Bright(c), 0.f, 1.f);
  return c + low * (Step(0, 0.2f, v) * (1 - v) * (1 - v)) + high * (v * v * (1 - Step(0.85f, 1, v)));
}

Colour WarmPrint(Colour c) { return Between(Saturate(Split(Curve(c, 0.55f), {-0.03f, 0.02f, 0.05f}, {0.13f, 0.04f, -0.12f}), 1.08f), {0.015f, 0.018f, 0.025f}, {1, 0.985f, 0.94f}); }
Colour ColdPrint(Colour c) { return Between(Saturate(Split(Curve(c, 0.6f), {-0.10f, 0.0f, 0.10f}, {-0.03f, 0.03f, 0.06f}), 0.86f), {0.01f, 0.02f, 0.035f}, {0.96f, 0.99f, 1}); }
Colour TealAndOrange(Colour c) {
  // Skin and wood one way, all the rest the other.
  const float warm = Step(-0.05f, 0.25f, c.r - c.b);
  return Saturate(Split(Curve(c, 0.45f), {-0.18f, 0.02f, 0.13f}, Mix({0.04f, 0.03f, 0.0f}, {0.18f, 0.03f, -0.16f}, warm)), 1.1f);
}
Colour Bleached(Colour c) {
  const float v = Curve(Bright(c), 0.9f);
  const Colour over{c.r < 0.5f ? 2 * c.r * v : 1 - 2 * (1 - c.r) * (1 - v), c.g < 0.5f ? 2 * c.g * v : 1 - 2 * (1 - c.g) * (1 - v), c.b < 0.5f ? 2 * c.b * v : 1 - 2 * (1 - c.b) * (1 - v)};
  return Saturate(Mix(c, over, 0.75f), 0.5f);
}
Colour Faded(Colour c) { return Between(Saturate(Split(Curve(c, 0.15f), {0.02f, 0.0f, 0.06f}, {0.06f, 0.03f, -0.06f}), 0.78f), {0.105f, 0.095f, 0.115f}, {0.95f, 0.93f, 0.87f}); }
Colour Crossed(Colour c) { return Saturate({Curve(c.r, 1.0f), Mix(Curve(c.g, 0.8f), c.g, 0.2f) * 0.98f + 0.015f, Mix(0.11f, 0.82f, std::pow(std::clamp(c.b, 0.f, 1.f), 0.95f))}, 1.12f); }
Colour Tape(Colour c) {
  c = Saturate(c, 1.18f);
  return Between({std::pow(std::max(c.r, 0.f), 0.92f), std::pow(std::max(c.g, 0.f), 0.96f), std::pow(std::max(c.b, 0.f), 0.9f)}, {0.06f, 0.055f, 0.075f}, {0.93f, 0.95f, 0.93f});
}
Colour Night(Colour c) {
  const Colour dark = Curve(Saturate(c, 0.42f), 0.3f);
  return {std::pow(std::max(dark.r, 0.f), 1.45f) * 0.52f, std::pow(std::max(dark.g, 0.f), 1.35f) * 0.66f, std::pow(std::max(dark.b, 0.f), 1.15f) * 0.92f + 0.012f};
}
Colour BlackAndWhite(Colour c) { return Grey(Curve(0.34f * c.r + 0.54f * c.g + 0.12f * c.b, 0.6f)); }
Colour Silver(Colour c) { return Between(Grey(Curve(0.5f * c.r + 0.42f * c.g + 0.08f * c.b, 1)), {0.03f, 0.026f, 0.022f}, {0.98f, 0.965f, 0.94f}); }

struct Named {
  const char* name;
  Colour (*of)(Colour);
};
constexpr Named kStocks[] = {{"Warm print", WarmPrint}, {"Cold print", ColdPrint}, {"Teal and orange", TealAndOrange}, {"Bleached", Bleached}, {"Faded", Faded},
                             {"Cross processed", Crossed}, {"Tape", Tape}, {"Night", Night}, {"Black and white", BlackAndWhite}, {"Silver", Silver}};
}  // namespace

const std::vector<const char*>& StockNames() {
  static const std::vector<const char*> names = [] {
    std::vector<const char*> out;
    for (const Named& s : kStocks) out.push_back(s.name);
    return out;
  }();
  return names;
}

bool Stock(const std::string& name, Lut& out) {
  for (const Named& s : kStocks) {
    if (name != s.name) continue;
    constexpr int kSide = 33;
    out.size = kSide;
    out.values.clear();
    out.values.reserve(kSide * kSide * kSide * 3);
    for (int b = 0; b < kSide; ++b)
      for (int g = 0; g < kSide; ++g)
        for (int r = 0; r < kSide; ++r) {
          const Colour c = s.of({r / (kSide - 1.f), g / (kSide - 1.f), b / (kSide - 1.f)});
          for (const float v : {c.r, c.g, c.b}) out.values.push_back(std::clamp(v, 0.f, 1.f));
        }
    return true;
  }
  return false;
}
}  // namespace dolly
