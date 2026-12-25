#pragma once
// The look in use: its commands, its files, and what it means for the frame at hand.
#include <string>

#include "core/look.h"
#include "plugin/ppc.h"

namespace dolly::looks {
bool Command(const std::string& line, std::string& reply);  // false when it is not one of these
const Look& Get();
bool Put(const Look& look);  // all of it at once, for undo. False when its colour table is gone; the rest is there then
void SetShape(int width, int height);  // of the picture
void Frame(PPCContext& ctx, double clock, bool world);  // once a drawn frame, after the camera is known. world: there is one on screen
float FocusNow();  // how far away the picture is sharp, in metres
void Leave(PPCContext& ctx);
}  // namespace dolly::looks
