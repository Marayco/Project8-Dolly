#pragma once
// The sun, the light of the sky, and who is in the picture. (Fog is drawn with the other effects.) Everything goes back to the game's own when Dolly lets go of it.
#include <cstdint>

#include "core/look.h"
#include "core/math.h"
#include "plugin/ppc.h"

namespace dolly::world {
void Frame(PPCContext& ctx, const World& want);  // once a drawn frame
// Where the sun stands, from here. False when this place has none.
bool Sun(Vec3& to);
bool Hides(std::uint32_t object);  // it is hidden, and by Dolly rather than by the game
}  // namespace dolly::world
