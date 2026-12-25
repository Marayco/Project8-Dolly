#pragma once
// The local skater and the board: reading a pose from the title and showing another one for the length of a drawn frame.
#include <string>
#include <vector>

#include "core/take.h"
#include "plugin/ppc.h"

namespace dolly::skater {
bool Find(PPCContext& ctx, std::string& problem);  // looks the skater up again; call when a recording or playback starts
bool Falling();                                    // the board is out of the game for now: he is on the ground, or on foot
bool Alive();                                      // still the same bodies in memory
std::vector<std::uint32_t> Objects();              // the title's own objects, skater and board; none when there are none
std::uint32_t Skeleton();                          // fingerprint of the bone names
std::size_t Board();                               // which part of a pose the board begins with
bool Read(PPCContext& ctx, Pose& out);                              // the parts only
void Show(PPCContext& ctx, const Pose& pose);  // until PutBack
void PutBack(PPCContext& ctx);
}  // namespace dolly::skater
