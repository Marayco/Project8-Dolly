#include "plugin/exporter.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

#include "plugin/camera.h"
#include "plugin/director.h"
#include "plugin/effects.h"
#include "plugin/movie.h"
#include "plugin/quality.h"

namespace dolly::exporter {
namespace {
// Frames the game draws before the first of them has surely reached the screen. The ones in between look the same.
constexpr int kBehind = 4;
constexpr std::size_t kWaiting = 3;  // pictures that may wait to be written

Settings g_settings;

// ---- the title's thread
struct Run {
  bool on = false;
  double from = 0, to = 0, each = 0;  // on the take; how far one picture is from the next
  int all = 0, picture = 0, moment = 0;
  double pending = 0;  // seconds the game has to move before the next moment is there
  bool settling = false;
  int held = 0;
  double was_clock = 0;
  bool was_path = true, was_paused = true;  // looked through the camera path
  bool single = false;  // one picture, for its motion blur
  ULONGLONG started = 0;
} g_run;
// One picture of what is on screen now. Everything goes on meanwhile.
struct Still {
  bool on = false, wanted = false;
  int held = 0;
} g_still;
int g_resume = 0;  // frames until the take goes on after one was filmed: writing it took a moment, which must not count
std::string g_note, g_name;
std::filesystem::path g_last;  // the file or folder made last

// ---- shared with the presenting thread and the writer
struct Picture {
  std::vector<std::uint8_t> bgra;
  int width = 0, height = 0;
};
std::mutex g_lock;
std::condition_variable g_more;
std::deque<Picture> g_queue;
std::vector<std::vector<std::uint8_t>> g_spare;  // used again, because each is large
// Whether the presenting thread shall keep the next picture, and has done so. Changes only under the lock.
enum Keep { kIdle, kWanted, kTaken };
std::atomic<Keep> g_keep{kIdle};
std::atomic<bool> g_big{false};  // larger than the window
std::atomic<int> g_waited{0};
bool g_closing = false;
std::string g_problem;
int g_written = 0;
std::timed_mutex g_end;  // whoever waits for the writer
std::thread& g_writer = *new std::thread;  // never destroyed: the game may close in the middle of an export

void Write(std::filesystem::path to, Settings settings, bool single) {
  const bool com = single && SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
  Movie movie;
  Exposure exposure;
  std::string problem;
  std::vector<std::uint8_t> whole;
  int width = 0, height = 0;
  bool open = false;
  for (;;) {
    Picture p;
    {
      std::unique_lock lock(g_lock);
      g_more.wait(lock, [] { return !g_queue.empty() || g_closing; });
      if (g_queue.empty()) break;
      p = std::move(g_queue.front());
      g_queue.pop_front();
    }
    if (problem.empty() && !open) {
      width = p.width, height = p.height;
      std::error_code ignored;
      if (single) open = true, std::filesystem::create_directories(to.parent_path(), ignored);
      else open = movie.Open(to, settings.pictures, width, height, settings.fps, problem);
    }
    if (problem.empty() && (p.width != width || p.height != height)) problem = "The picture changed its size.";
    if (problem.empty()) {
      const std::uint8_t* picture = p.bgra.data();
      bool ready = true;
      if (settings.blur > 1) {
        exposure.Add(p.bgra.data(), p.bgra.size());
        if (ready = exposure.count() == settings.blur; ready) exposure.Finish(whole), picture = whole.data();
      }
      if (ready && (single ? WritePicture(to, picture, width, width, height, problem) : movie.Add(picture, problem))) {
        std::lock_guard lock(g_lock);
        ++g_written;
      }
    }
    std::lock_guard lock(g_lock);
    g_spare.push_back(std::move(p.bgra));
    if (!problem.empty()) g_problem = problem;
  }
  const bool closed = movie.Close(problem);
  if (com) CoUninitialize();
  std::lock_guard lock(g_lock);
  if (!closed && g_problem.empty()) g_problem = problem;
  // Stopped before the first picture was whole. Start chose a name that was free, so this is only ever its own.
  std::error_code ignored;
  if (!g_written) std::filesystem::remove(to, ignored);
}
void WriteStill(std::filesystem::path to) {
  Picture p;
  {
    std::unique_lock lock(g_lock);
    g_more.wait(lock, [] { return !g_queue.empty() || g_closing; });
    if (g_queue.empty()) return;
    p = std::move(g_queue.front());
    g_queue.pop_front();
  }
  std::string problem;
  std::error_code ignored;
  std::filesystem::create_directories(to.parent_path(), ignored);
  const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
  const bool ok = WritePicture(to, p.bgra.data(), p.width, p.width, p.height, problem);
  if (com) CoUninitialize();
  if (!ok) std::filesystem::remove(to, ignored);  // the name was free, so this is only ever its own
  std::lock_guard lock(g_lock);
  if (ok) g_written = 1;
  else g_problem = problem;
}
// Lets the writer finish what it has, and makes the movie whole. False when that takes longer.
bool Finish(DWORD longest) {
  {
    std::lock_guard lock(g_lock);
    g_closing = true;
    g_keep = kIdle;
  }
  g_more.notify_all();
  std::unique_lock end(g_end, std::chrono::milliseconds(longest));
  if (!end) return false;
  if (!g_writer.joinable()) return true;
  if (WaitForSingleObject(g_writer.native_handle(), longest) != WAIT_OBJECT_0) return false;
  g_writer.join();
  return true;
}

std::filesystem::path Folder() {
#ifdef DOLLY_DEV
  // A test must not put its pictures between the user's own.
  if (GetEnvironmentVariableW(L"DOLLY_FOLDER", nullptr, 0)) return director::Folder() / L"videos";
#endif
  PWSTR base = nullptr;
  std::filesystem::path out;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Videos, 0, nullptr, &base))) out = std::filesystem::path(base) / L"Project 8 Dolly";
  CoTaskMemFree(base);
  return out;
}

// From where to where on the take, and how many pictures that is.
bool Plan(Run& run, std::string& problem, bool single = false) {
  const director::Status d = director::Get();
  const auto& keys = d.path->keys();
  if (!d.frames || d.recording) return problem = d.recording ? "Stop recording first." : "Record or open a take first.", false;
  const bool path = !single && g_settings.part == 0;
  if (path && keys.size() < 2) return problem = "Add two keys or more first, or export the whole take.", false;
  run.from = path ? keys.front().time : 0;
  run.to = path ? std::min(keys.back().time, d.length) : d.length;
  const double rate = std::fabs(d.rate);
  if (rate < 0.01) return problem = "Choose a take speed first.", false;
  if (run.to - run.from < 0.001) return problem = "The path starts after the take ends.", false;
  run.each = rate / g_settings.fps;
  if (single) {
    run.single = true, run.all = 1, run.from = std::min(d.clock, std::max(d.length - run.each / 2, 0.0));
    if (d.rate < 0) run.from = std::max(d.clock, std::min(run.each / 2, d.length)), run.each = -run.each;
    return true;
  }
  run.all = static_cast<int>(std::floor((run.to - run.from) / run.each + 1e-6)) + 1;
  if (d.rate < 0) std::swap(run.from, run.to), run.each = -run.each;
  return true;
}
void SetClock(PPCContext& ctx, double at) {
  char line[64];
  std::string ignored;
  std::snprintf(line, sizeof line, "seek %.6f", std::max(at, 0.0));
  director::Command(ctx, line, ignored);
}
// Where the moment on hand is on the take. The shutter is open for half of a picture's time.
double Clock(const Run& r) { return r.from + r.each * (r.picture + (g_settings.blur > 1 ? 0.5 * r.moment / g_settings.blur : 0)); }

bool Ready(std::string& problem) {
  if (!Finish(10'000)) return problem = "The last export is still being written.", false;
  std::lock_guard lock(g_lock);
  g_queue.clear();
  g_closing = false;
  g_problem.clear();
  g_written = 0;
  g_big = g_settings.big && quality::Get().size > 100.5f;
  g_waited = 0;
  effects::KeepBig(g_big);
  return true;
}
// The first name that is free. They count on from the last one, so that a new picture is never one that was looked at before.
std::filesystem::path FreeName(const std::filesystem::path& folder, const std::string& word) {
  std::error_code ignored;
  int last = 0;
  for (const auto& e : std::filesystem::directory_iterator(folder, ignored))
    if (const std::wstring name = e.path().stem().wstring(), start = std::wstring(word.begin(), word.end()) + L" "; !_wcsnicmp(name.c_str(), start.c_str(), start.size())) last = std::max(last, _wtoi(name.c_str() + start.size()));
  for (int n = std::clamp(last, 0, 1'000'000) + 1;; ++n) {
    const std::filesystem::path to = folder / (word + " " + std::to_string(n));
    const auto there = [&](const char* end) { return std::filesystem::exists(std::filesystem::path(to) += end, ignored); };
    if (!there("") && !there(".png") && !there(".mp4")) return to;
  }
}
std::string Done() { return "Exported " + g_name + " to Videos\\Project 8 Dolly."; }

bool StartStill(std::string& problem) {
  if (g_run.on) return problem = "Stop the export first.", false;
  if (g_still.on) return true;  // one at a time
  const std::filesystem::path folder = Folder();
  if (folder.empty()) return problem = "The Videos folder could not be found.", false;
  std::filesystem::path to = FreeName(folder, "frame");
  to += ".png";
  if (!Ready(problem)) return false;
  g_note.clear();
  g_last = to;
  g_name = to.filename().string();
  g_still = {true};
  g_writer = std::thread(WriteStill, to);
  return true;
}
void StillFrame() {
  bool over;
  {
    std::lock_guard lock(g_lock);
    if (++g_still.held > kBehind && !g_still.wanted) g_still.wanted = true, g_keep = kWanted;
    // Nothing is presented while the window is minimised.
    if (g_still.held > 600 && g_keep == kWanted) g_problem = "There was no picture to keep.", g_keep = kIdle;
    over = g_written || !g_problem.empty() || g_closing;
  }
  if (!over || !Finish(1000)) return;
  g_still.on = false;
  effects::KeepBig(false);
  std::lock_guard lock(g_lock);
  g_spare.clear();
  g_note = g_written ? Done() : "This frame was not exported. " + g_problem;
}

bool Start(PPCContext& ctx, std::string& problem, bool single = false) {
  if (g_run.on) return problem = "An export is running already.", false;
  if (g_still.on) return problem = "The last frame is still being written.", false;
  Run run;
  if (!Plan(run, problem, single)) return false;
  const std::filesystem::path folder = Folder();
  if (folder.empty()) return problem = "The Videos folder could not be found.", false;
  std::filesystem::path to = FreeName(folder, single ? "frame" : "clip");
  if (single) to += ".png";
  else if (!g_settings.pictures) to += ".mp4";
  const director::Status d = director::Get();
  run.was_clock = d.clock;
  run.was_path = d.use_path;
  run.was_paused = d.paused || !d.playing;
  std::string reply;
  if (!d.playing) director::Command(ctx, "play 1", reply);
  if (!director::Get().playing) return problem = reply.rfind("error: ", 0) == 0 ? reply.substr(7) : reply, false;
  director::Command(ctx, "pause 1", reply);
  if (!single && g_settings.part == 0) director::Command(ctx, "usepath 1", reply);
  if (!Ready(problem)) return false;
  g_note.clear();
  g_name = to.filename().string();
  g_last = to;
  run.on = run.settling = true;
  run.held = -1;  // this frame is not drawn yet
  run.started = GetTickCount64();
  g_run = run;
  if (camera::Free()) camera::Place(camera::Current());  // it stops where it is
  SetClock(ctx, Clock(g_run));
  g_writer = std::thread(Write, to, g_settings, single);
  return true;
}

// Waits for what is still being written, which is a moment's work.
void End(PPCContext* ctx, const std::string& why) {
  if (!g_run.on) return;
  g_run.on = false;
  while (!Finish(60'000)) {}
  effects::KeepBig(false);
  std::lock_guard lock(g_lock);
  g_spare.clear();
  const bool whole = g_written >= g_run.all;
  g_note = !g_problem.empty() ? "Export stopped. " + g_problem : whole ? Done() : g_written ? "Stopped. " + g_name + " has the first " + std::to_string(g_written) + " pictures." : why;
  if (!ctx) return;
  std::string ignored;
  if (!g_run.was_path) director::Command(*ctx, "usepath 0", ignored);
  if (director::Get().playing) SetClock(*ctx, g_run.was_clock);
  if (g_run.single && !g_run.was_paused) g_resume = 2;
}
}  // namespace

const Settings& Get() { return g_settings; }
bool Single() { return g_run.on && g_run.single; }
int Pictures() {
  if (g_settings.part == 2) return 1;
  Run run;
  std::string ignored;
  return Plan(run, ignored) ? run.all : 0;
}
Status Now() {
  Status s;
  s.running = g_run.on;
  s.note = g_note;
  s.name = g_name;
  if (s.running) {
    s.all = g_run.all;
    s.done = g_run.picture;
    if (s.done >= 3) s.left = (GetTickCount64() - g_run.started) / 1000.0 / s.done * (s.all - s.done);
  }
  return s;
}
void OpenFolder() {
  std::filesystem::path folder = Folder();
  if (folder.empty()) return;
  std::error_code ignored;
  std::filesystem::create_directories(folder, ignored);
  // With the last one chosen, so that nobody opens another by mistake.
  director::OpenFolder(folder, !g_last.empty() && std::filesystem::exists(g_last, ignored) ? g_last : std::filesystem::path());
}
bool Framing() { return g_still.on && !(g_still.wanted && g_keep != kWanted); }
bool Moving() { return g_run.on && (g_run.picture || g_run.moment); }
float Stretch() {
  if (!g_run.on || g_run.picture < 3) return 7.f * g_settings.blur * g_settings.fps / 60;
  return static_cast<float>((GetTickCount64() - g_run.started) / 1000.0 / g_run.picture * g_settings.fps);
}
void Leave() {
  End(nullptr, "The export was stopped.");
  // A picture that is being written gets finished, and one that has not come yet does not come any more.
  if (g_still.on) {
    while (!Finish(60'000)) {}
    g_still.on = false;
  }
  effects::KeepBig(false);
}
void Closing() { Finish(10'000); }

bool Command(PPCContext& ctx, const std::string& line, std::string& reply) {
  std::istringstream in(line);
  std::string word, sub, problem;
  if (!(in >> word) || word != "export") return false;
  in >> sub;
  int n = 0;
  // One frame is a film of one picture when it is to have motion blur, which needs the moments after it.
  const auto frame = [&] {
    const director::Status d = director::Get();
    if (g_settings.blur > 1 && d.playing && !d.recording && !d.cinematic && std::fabs(d.rate) >= 0.01f && !g_still.on) Start(ctx, problem, true);
    else StartStill(problem);
  };
  if (sub == "start") g_settings.part == 2 ? frame() : static_cast<void>(Start(ctx, problem));
  else if (sub == "stop") End(&ctx, "The export was stopped.");
  else if (sub == "frame") frame();
  else if (sub == "folder") OpenFolder();
  else if (sub == "show") {
  } else if (g_run.on) problem = "Stop the export first.";
  else if (sub == "fps") {
    if (in >> n && n >= 1 && n <= 240) g_settings.fps = n;
    else problem = "say 1 to 240 pictures a second";
  } else if (sub == "blur") {
    if (in >> n && n >= 1 && n <= 64) g_settings.blur = n;
    else problem = "say 1 to 64 moments a picture";
  } else if (sub == "pictures" || sub == "big") {
    if (in >> n) (sub == "pictures" ? g_settings.pictures : g_settings.big) = n != 0;
    else problem = "say 0 or 1";
  } else if (sub == "part") {
    if (in >> n && n >= 0 && n <= 2) g_settings.part = n;
    else problem = "say 0 for the path, 1 for the whole take or 2 for this frame";
  } else problem = "export start, stop, frame, fps, blur, pictures, part, big or show";
  const Status s = Now();
  char text[256];
  std::snprintf(text, sizeof text, "export %s %d of %d fps %d blur %d pictures %d part %d big %d %s", s.running ? "running" : "idle", s.done, s.all, g_settings.fps, g_settings.blur, g_settings.pictures, g_settings.part, g_settings.big, s.note.c_str());
  reply = problem.empty() ? text : "error: " + problem;
  return true;
}

void Frame(PPCContext& ctx) {
  if (g_still.on) StillFrame();
  if (std::string ignored; g_resume && !--g_resume && director::Get().playing) director::Command(ctx, "pause 0", ignored);
  Run& r = g_run;
  if (!r.on) return;
  {
    bool over;
    {
      std::lock_guard lock(g_lock);
      over = !g_problem.empty() || g_closing;
    }
    if (over || !director::Get().playing) return End(&ctx, director::Get().note.empty() ? "The export was stopped." : director::Get().note);
  }
  if (r.settling) {
    {
      std::lock_guard lock(g_lock);
      // The writer sets the pace when it is the slower one.
      if (++r.held >= kBehind && g_keep == kIdle && g_queue.size() < kWaiting) g_keep = kWanted;
      if (g_keep != kTaken) return;
      g_keep = kIdle;
    }
    r.settling = false;
    const double before = Clock(r);
    if (++r.moment >= g_settings.blur) r.moment = 0, ++r.picture;
    if (r.picture >= r.all) return End(&ctx, "");
    // The game's own clock follows the take's, whatever the take's speed: as it would on screen.
    r.pending = std::fabs(Clock(r) - before) / std::fabs(r.each) / g_settings.fps;
  }
  if (r.pending > 1e-9) return;  // Step is using it up
  SetClock(ctx, Clock(r));
  r.settling = true;
  r.held = 0;
}

bool Step(float speed, float& seconds) {
  if (!g_run.on) return false;
  // No further at once than the game is used to.
  const double now = std::min(g_run.pending, 1 / 60.0);
  g_run.pending -= now;
  seconds = static_cast<float>(now * speed);
  return true;
}

bool Wants() { return g_keep == kWanted; }
bool WantsBig() { return g_big; }
bool Waits() {
  if (++g_waited < 90) return true;
  return g_big = false;
}
void Take(const std::uint8_t* pixels, int width, int height, bool red_first) {
  if (!Wants()) return;
  Picture p;
  p.width = width, p.height = height;
  g_waited = 0;
  {
    std::lock_guard lock(g_lock);
    if (!g_spare.empty()) p.bgra = std::move(g_spare.back()), g_spare.pop_back();
  }
  const std::size_t bytes = static_cast<std::size_t>(width) * height * 4;
  p.bgra.resize(bytes);
  if (!red_first) std::copy_n(pixels, bytes, p.bgra.data());
  else
    for (std::size_t i = 0; i < bytes; i += 4) p.bgra[i] = pixels[i + 2], p.bgra[i + 1] = pixels[i + 1], p.bgra[i + 2] = pixels[i], p.bgra[i + 3] = 255;
  {
    std::lock_guard lock(g_lock);
    if (g_keep != kWanted) return;  // it was stopped meanwhile
    g_queue.push_back(std::move(p));
    g_keep = kTaken;
  }
  g_more.notify_all();
}
void Fail(const char* why) {
  std::lock_guard lock(g_lock);
  g_problem = why;
  g_keep = kIdle;
}
}  // namespace dolly::exporter
