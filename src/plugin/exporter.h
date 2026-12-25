#pragma once
// Films the take one picture at a time: the game moves on by exactly one picture's time, and waits until that picture is kept.
#include <cstdint>
#include <string>

#include "plugin/ppc.h"

namespace dolly::exporter {
struct Settings {
  int fps = 60;
  int blur = 1;           // moments that make up one picture; 1 is no motion blur
  bool pictures = false;  // PNG files instead of an MP4
  int part = 0;           // 0 from the first key to the last, 1 the whole take, 2 only the frame on screen
  bool big = true;        // as large as the game draws, when that is larger than the window
};
struct Status {
  bool running = false;
  int done = 0, all = 0;     // pictures
  double left = -1;          // seconds, or less than 0 while nobody knows
  std::string note;          // how the last one ended
  std::string name;          // of the file or folder
};
bool Command(PPCContext& ctx, const std::string& line, std::string& reply);  // false when it is not one of these
const Settings& Get();
Status Now();
int Pictures();  // how many the settings would make of the take and path on hand; 0 when there is nothing to film
bool Single();             // what runs is one picture with motion blur, from wherever the camera is
bool Framing();            // the one picture is still to come, and nothing of the game's own may be over it
bool Moving();             // the film is past its first moment, so what changes now may take its time
float Stretch();           // how many real seconds go by for each second of the film
void Leave();
void Closing();  // the window goes away, on any thread: makes the file whole before the game ends

// On the title's thread.
void Frame(PPCContext& ctx);           // once a drawn frame, before anything is placed
bool Step(float speed, float& seconds);  // while exporting: how far the game's clock moves next

// On the presenting thread: whether this picture is to be kept, and the picture itself.
bool Wants();
bool WantsBig();  // at the size the game draws at
bool Waits();     // that is not there yet: whether to wait for it any longer
void Take(const std::uint8_t* pixels, int width, int height, bool red_first);
void Fail(const char* why);
}  // namespace dolly::exporter
