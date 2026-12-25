#pragma once
// The take, its playback, and the camera path over it. Everything here runs on the title's own thread.
#include <filesystem>
#include <string>
#include <vector>

#include "core/path.h"
#include "core/take.h"
#include "plugin/camera.h"
#include "plugin/ppc.h"

namespace dolly::director {
// Answers a command, or returns false when it is not one of the director's.
bool Command(PPCContext& ctx, const std::string& line, std::string& reply);
std::string Describe();
struct Status {
  bool recording = false, playing = false, paused = false, loop = true, use_path = true, cinematic = false;
  double clock = 0, length = 0;
  std::size_t frames = 0;
  float rate = 1;
  const Path* path = nullptr;
  std::string note;  // why something stopped, or did not start
};
Status Get();
std::filesystem::path Folder();  // the user's own Dolly folder
void OpenFolder(const std::filesystem::path& folder, const std::filesystem::path& chosen = {});  // in Windows, with one file in it chosen
Take::Label About(const std::string& take);  // a saved one, for the list
std::string Spoken(std::string place);        // "Z_Houses" as people say it
std::vector<std::string> Names(const char* folder);  // saved "takes", "paths" or "looks", or the "luts" someone put there
// The file for a name typed by hand. Makes the folder.
bool FileFor(const char* folder, const std::string& name, std::filesystem::path& out, std::string& problem);
bool WriteFile(const std::filesystem::path& file, const std::string& text);  // whole, or not at all
bool ReadFile(const std::filesystem::path& file, std::string& text);
// Where the skater is, played back or live. False when there is none.
bool SkaterAt(PPCContext& ctx, Vec3& out);
// How far away the path wants the picture sharp, when the path is what is shown and some of its keys say so. The others use the usual.
bool PathFocus(float usual, float& out);

// The skater may have another body now: carries on with that one. sure: looks even when nothing seems to have changed. False when the
// take does not fit him.
bool Again(PPCContext& ctx, bool sure);
void Stop();  // without a word: the level was left on purpose
// Asks for files somebody sent, and copies them to where Dolly keeps its own. Takes as long as the person does, so not on the title's
// thread. Says what happened; nothing when they thought better of it.
std::string AddFiles(void* window);
// Stops when the level was left. A recording is kept, as however it ends. False when it did.
bool Watch();
// Around one drawn frame. game_seconds is how far the title's clock moved, real_seconds how far ours did.
void BeforeDraw(PPCContext& ctx, const camera::Shot& title, float game_seconds, float real_seconds);
void AfterDraw(PPCContext& ctx);
// Gives the skater and everybody else their own bodies back. The port hands a drawn frame to threads of its own, which read the bones
// where they lie, and are still at it when the title is done drawing. So this comes as late as it can: before the title moves anything.
void PutBack(PPCContext& ctx);
bool WantsPad();  // playback keeps the controller from the hidden live skater
void Leave(PPCContext& ctx);
}  // namespace dolly::director
