#pragma once
// Makes the game draw better, with Dolly open or closed: its own drawing settings, how far it bothers with small things, and
// two effects of Dolly's own.
#include <string>

#include "core/quality.h"
#include "plugin/ppc.h"

namespace dolly::quality {
const Quality& Get();
bool NeedsRestart();  // the sharper textures come, or go, with the next start of the game
bool ShadowsStuck();  // so are finer shadows
bool Command(const std::string& line, std::string& reply);  // false when it is not one of these
void Load();                                                // from Dolly's folder
void Frame(int width, int height);                          // of the window, once a drawn frame
void Leave();                                               // everything as the game had it
std::string Describe();
}  // namespace dolly::quality
