#pragma once
// The sun, the light of the sky, and who is in the picture. (Fog is drawn with the other effects.) Everything goes back to the game's own when Dolly lets go of it.
#include "core/look.h"
#include "plugin/ppc.h"

namespace dolly::world {
void Frame(PPCContext& ctx, const World& want);  // once a drawn frame
}  // namespace dolly::world
