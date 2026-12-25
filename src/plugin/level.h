#pragma once
// Where in the game we are, and the way from its main menu to a part of town, taken with the game's own scripts.
#include <string>

#include "plugin/ppc.h"

namespace dolly::level {
bool InMenu(PPCContext& ctx);  // the game's main menu, or something that belongs to it
std::string Here();            // the part of town the skater is in, "z_houses" for one; empty when there is none

// Goes into Free Skate there, from the main menu, the way the menu does. An empty place is where Free Skate always starts.
// only_ask: says whether it could, and stays.
bool Go(PPCContext& ctx, const std::string& place, std::string& problem, bool only_ask = false);
enum class Trip { None, Going, There, Failed };
Trip Step(PPCContext& ctx, float seconds, std::string& problem);  // once a drawn frame; There and Failed are said once
bool Going();
}  // namespace dolly::level
