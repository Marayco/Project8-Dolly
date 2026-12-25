#pragma once
// Some parts of town are lit another way: the garage where Free Skate starts has its own bloom, haze and light on the skater. The
// title goes by where its own skater and camera are, which is not what a take or the free camera shows. This goes by what is shown.
#include <string>

#include "core/math.h"
#include "plugin/ppc.h"

namespace dolly::lighting {
struct Shown {
  bool take = false;    // a take is on screen, so its skater stands in for the title's
  Vec3 skater, camera;  // the skater only with a take
  bool moving = false;  // the title's clock runs: a change may take a moment, as it does in the title
  float stretch = 1;    // real seconds for one of the title's: a film is made slower than it plays
};
// Once a drawn frame, after everything is in its place. shown: null when the title shows its own.
void Frame(PPCContext& ctx, const Shown* shown);
void Fade(PPCContext& ctx, float seconds);  // what the title does for the light on everybody right where it draws its HUD
void PutBack();  // before the title moves anything: the light on its skater
void Leave(PPCContext& ctx);
std::string Describe();
}  // namespace dolly::lighting
