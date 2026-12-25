#pragma once
// Where in the game we are, and the way from its main menu to a part of town, taken with the game's own scripts.
#include <string>

#include "plugin/ppc.h"

namespace dolly::level {
bool InMenu(PPCContext& ctx);  // the game's main menu, or something that belongs to it
std::string Here();            // the part of town the skater is in, "z_houses" for one; empty when there is none

// Who skates: places in kSkaters.
int Who(PPCContext& ctx);                 // the one there now; -1 when that is nobody the game's menus know
bool FreeSkate();                         // the one mode that lets anybody on the board
bool Unlocked(PPCContext& ctx, int who);  // in the career that is loaded
// Puts somebody else on the board, where he stands. Free Skate only. The game takes a few seconds for it.
bool Swap(PPCContext& ctx, int who, std::string& problem);
bool Changing();            // somebody is waiting to get on the board, or getting on it
bool Swapping(bool& last);  // until then what was known of his body may change any moment; last: this is the end of it

// Goes into Free Skate there, from the main menu, the way the menu does. An empty place is where Free Skate always starts.
// only_ask: says whether it could, and stays.
bool Go(PPCContext& ctx, const std::string& place, int who, std::string& problem, bool only_ask = false);
enum class Trip { None, Going, There, Failed };
Trip Step(PPCContext& ctx, float seconds, std::string& problem);  // once a drawn frame; There and Failed are said once. None can have a problem as well: with the skater
bool Going();
}  // namespace dolly::level
