#pragma once
// The take, its playback, and the camera path over it. Everything here runs on the title's own thread.
#include <string>
#include <vector>

#include "core/path.h"
#include "plugin/camera.h"
#include "plugin/ppc.h"

namespace dolly::director {
// Answers a command, or returns false when it is not one of the director's.
bool Command(PPCContext& ctx, const std::string& line, std::string& reply);
std::string Describe();
struct Status {
  bool recording = false, playing = false, paused = false, loop = true, use_path = true;
  double clock = 0, length = 0;
  std::size_t frames = 0;
  float rate = 1;
  const Path* path = nullptr;
  std::string note;  // why something stopped, or did not start
};
Status Get();
std::vector<std::string> Names(const char* folder);  // saved "takes" or "paths"

// Around one drawn frame. game_seconds is how far the title's clock moved, real_seconds how far ours did.
void BeforeDraw(PPCContext& ctx, const camera::Shot& title, float game_seconds, float real_seconds);
void AfterDraw(PPCContext& ctx);
bool WantsPad();  // playback keeps the controller from the hidden live skater
void Leave();
}  // namespace dolly::director
