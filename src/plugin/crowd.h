#pragma once
// Everyone and everything else that moves: recorded with the skater, and shown again with him, so that they stop when he stops.
#include <cstdint>
#include <vector>

#include "core/take.h"
#include "plugin/ppc.h"

namespace dolly::crowd {
std::vector<std::uint32_t> People(PPCContext& ctx);  // without the skaters
std::vector<std::uint32_t> Cars(PPCContext& ctx);

void StartRecording();
void Record(PPCContext& ctx, Take& take, double time);  // once a drawn frame

// Playing: those who are here now stand in for those in the take, as like them as there are. The rest are out of the picture.
void Show(PPCContext& ctx, const Take& take, double time);
void PutBack(PPCContext& ctx);    // after the drawn frame
void EndPlaying(PPCContext& ctx);  // everyone goes on with what they were doing
void Forget();                     // another take: who was who no longer holds
bool Playing();  // who is in the picture is decided here now
std::string Describe();
}  // namespace dolly::crowd
