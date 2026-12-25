#pragma once
// Dolly's menu, drawn over the game in the game's own style. It changes things only through Dolly's own commands, the same ones the launcher sends.
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace dolly::ui {
struct Stage {
  bool open = false;    // the menu is up; otherwise only small signs are drawn
  bool flying = false;  // the mouse turns the camera, so the menu only shows
  bool looking = false; // the right mouse button turns the camera for a moment
  bool lobby = false;   // the game is in its own main menu: there is nobody to film, only files to look after
  bool clean = false;   // nothing but news belongs on the picture
  bool frozen = false, hud = true;
  // Places in kSkaters. In the main menu: who the takes are opened with, or -1 for whoever skated them. In a level: who is there.
  int skater = -1;
  std::uint64_t locked = 0;  // a bit for each who is not unlocked yet
  bool swap = false;         // the game lets somebody else on the board here
  float speed = 1;      // of the game
  float fly_speed = 6;  // of the camera, metres a second
  std::function<std::string(const std::string&)> run;
};
// A short message on screen for a few seconds. Keys are written in brackets: "[F8] opens Dolly", or "[@record]" for whatever
// key that is now.
void Say(const std::string& text);
bool Run(const Stage& stage, const std::string& command);  // says what went wrong
void Noticed(const std::string& command);  // it was done without the menu
bool HasSigns();                                           // something to show while the menu is closed
void Draw(const Stage& stage, float scale);
void Frame(const Stage& stage);  // once a drawn frame, shown or not: keeps what was just recorded and goes back to the game
void Closed();  // drops half-made changes and old messages

// What a key does, by the name of its binding (core/keymap.h). repeat: the key is being held down.
void Do(const Stage& stage, std::string_view id, bool repeat = false);
}  // namespace dolly::ui
