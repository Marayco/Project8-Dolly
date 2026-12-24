#pragma once
// Dolly's menu, drawn over the game in the game's own style. It changes things only through Dolly's own commands, the same ones the launcher sends.
#include <functional>
#include <string>

namespace dolly::ui {
struct Stage {
  bool open = false;    // the menu is up; otherwise only small signs are drawn
  bool flying = false;  // the mouse turns the camera, so the menu only shows
  bool looking = false; // the right mouse button turns the camera for a moment
  bool clean = false;   // nothing but news belongs on the picture
  bool frozen = false, hud = true;
  float speed = 1;      // of the game
  float fly_speed = 6;  // of the camera, metres a second
  std::function<std::string(const std::string&)> run;
};
// A short message on screen for a few seconds. Keys are written in brackets: "[F8] opens Dolly".
void Say(const std::string& text);
bool Run(const Stage& stage, const std::string& command);  // says what went wrong
bool HasSigns();                                           // something to show while the menu is closed
void Draw(const Stage& stage, float scale);
void Closed();  // drops half-made changes and old messages

// Shared with the hotkeys, so a key does exactly what the button does.
void Scrub(const Stage& stage, double seconds);  // moves the playhead, putting the take on screen first if need be
void AddKey(const Stage& stage);
}  // namespace dolly::ui
