#pragma once
// Draws Dolly's interface into the picture the game is about to show. The finished frames the game keeps for itself stay clean.
#include <functional>
#include <string>

#include "plugin/window.h"

namespace dolly::overlay {
bool Install(std::string& problem);
bool Remove();  // false when the game stopped presenting before Dolly's objects could be freed, so this code has to stay

struct Focus {
  bool mouse = false, typing = false;  // the interface is using them
  bool held = false;                   // the left button is down
};
// On the title's thread, once a drawn frame. build gets the interface scale; with nothing to show, pass show = false.
Focus Frame(const window::Input& input, float seconds, bool show, const std::function<void(float)>& build);
void Size(int& width, int& height);  // of the picture in the window
#ifdef DOLLY_DEV
bool Shot(const std::string& file);  // the next presented picture, interface included, as a .bmp
#endif
}  // namespace dolly::overlay
