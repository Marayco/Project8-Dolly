#pragma once
// The game's window: collects the keyboard and mouse for Dolly, and keeps them from the game while Dolly is using them.
#include <cstdint>
#include <vector>

namespace dolly::window {
struct Event {
  enum Type : std::uint8_t { kKey, kChar, kMouse, kButton, kWheel, kBlur, kAway } type;
  // kBlur: the window lost the keyboard. kAway: the pointer is gone, because the mouse turns the camera now.
  bool down = false, repeat = false;
  std::uint32_t code = 0;  // virtual key, UTF-16 unit or mouse button
  float x = 0, y = 0;      // mouse in window pixels, or wheel steps in y
};
// What Dolly wants from the window. Look hides the pointer, holds it still and reports how far the mouse moved.
struct Mode {
  bool menu = false, look = false, keys = false;
};
struct Input {
  std::vector<Event> events;
  float look_x = 0, look_y = 0;  // mouse counts since the last call
  bool held[256] = {};
  float width = 0, height = 0;   // the window's picture area
};

bool Install();
bool Remove();  // false when another program hooked the window after Dolly, so this code has to stay
void Set(const Mode& mode);
void SetPointer(int cursor);  // an ImGuiMouseCursor
bool PointerLocked();  // the port keeps the pointer to itself (its own mouse setting is on)
Input Take();
#ifdef DOLLY_DEV
void Post(std::uint32_t message, std::uintptr_t w, std::intptr_t l);  // as if it came from Windows
#endif
}  // namespace dolly::window
