#include "plugin/director.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "core/path.h"
#include "core/take.h"
#include "plugin/skater.h"

namespace dolly::director {
namespace {
Take g_take;
Path g_path;
Pose g_pose;
bool g_recording = false, g_playing = false, g_paused = false, g_loop = true, g_use_path = true, g_shown = false;
double g_clock = 0;  // recording: seconds so far; playing: where in the take
float g_rate = 1;
std::string g_note;

camera::Shot ToShot(Vec3 eye, const Basis& view, float fov) { return {eye, ToAngles(view), fov}; }

bool StartRecording(PPCContext& ctx, std::string& problem) {
  if (g_playing) {
    problem = "Stop playback before recording.";
    return false;
  }
  if (!skater::Find(ctx, problem)) return false;
  g_take.Clear();
  g_take.skeleton = skater::Skeleton();
  g_clock = 0;
  g_recording = true;
  g_note.clear();
  return true;
}

bool StartPlayback(PPCContext& ctx, std::string& problem) {
  if (g_recording) g_recording = false;
  if (!g_take.frames()) {
    problem = "There is no take. Record or load one first.";
    return false;
  }
  if (!skater::Find(ctx, problem)) return false;
  if (skater::Skeleton() != g_take.skeleton) {
    problem = "This take was recorded with a different skater body.";
    return false;
  }
  g_playing = true;
  g_paused = false;
  g_clock = 0;
  g_note.clear();
  return true;
}

// Files live in the user's own data folder, under plain names.
bool FileFor(const char* folder, const std::string& name, const wchar_t* ending, std::filesystem::path& out, std::string& problem) {
  const auto good = [](unsigned char c) { return std::isalnum(c) || c == ' ' || c == '-' || c == '_'; };
  if (name.empty() || name.size() > 64 || !std::all_of(name.begin(), name.end(), good) || name.front() == ' ' || name.back() == ' ') {
    problem = "Use a name of letters, numbers, spaces, - and _.";
    return false;
  }
  PWSTR base = nullptr;
  if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &base))) {
    problem = "The data folder could not be found.";
    return false;
  }
  out = std::filesystem::path(base) / L"Project8Dolly" / folder;
  CoTaskMemFree(base);
  std::error_code error;
  std::filesystem::create_directories(out, error);
  out /= name;
  out += ending;
  return true;
}

bool SavePath(const std::filesystem::path& file, std::string& problem) {
  std::filesystem::path part = file;
  part += L".part";
  {
    std::ofstream out(part, std::ios::binary | std::ios::trunc);
    out << g_path.Save();
    out.flush();
    if (!out) {
      problem = "The camera path could not be written.";
      return false;
    }
  }
  std::error_code error;
  std::filesystem::rename(part, file, error);
  if (error) problem = "The camera path could not be put in place.";
  return !error;
}

bool LoadPath(const std::filesystem::path& file, std::string& problem) {
  std::ifstream in(file, std::ios::binary);
  if (!in) {
    problem = "The camera path could not be opened.";
    return false;
  }
  std::ostringstream text;
  text << in.rdbuf();
  return g_path.Load(text.str(), problem);
}

// Switching between world and follow keeps every key where it is on screen.
void ChangeRules(const Rules& rules) {
  std::vector<Key> keys = g_path.keys();
  if (rules.frame != g_path.rules().frame) {
    Pose p;
    for (Key& k : keys)
      if (g_take.At(k.time, p)) k.position = rules.frame == Frame::Follow ? k.position - p.root() : k.position + p.root();
  }
  g_path.Change(rules, std::move(keys));
}

bool ParseEase(const std::string& word, Ease& out) {
  const char* const names[] = {"smooth", "linear", "in", "out", "inout", "hold"};
  for (int i = 0; i < 6; ++i)
    if (word == names[i]) {
      out = static_cast<Ease>(i);
      return true;
    }
  return false;
}
}  // namespace

std::string Describe() {
  char text[512];
  std::snprintf(text, sizeof text, "%s clock %.4f length %.4f frames %zu parts %zu mb %.1f rate %.3f paused %d loop %d path %d keys %zu aim %s frame %s%s%s",
                g_recording ? "recording" : g_playing ? "playing" : "idle", g_clock, g_take.length(), g_take.frames(), g_take.parts(), g_take.bytes() / 1048576.0, g_rate, g_paused,
                g_loop, g_use_path, g_path.keys().size(), g_path.rules().aim == Aim::LookAt ? "lookat" : "free",
                g_path.rules().frame == Frame::Follow ? "follow" : "world", g_note.empty() ? "" : " note ", g_note.c_str());
  return text;
}

Status Get() { return {g_recording, g_playing, g_paused, g_loop, g_use_path, g_clock, g_take.length(), g_take.frames(), g_rate, &g_path, g_note}; }

std::vector<std::string> Names(const char* folder) {
  std::vector<std::string> names;
  std::filesystem::path any;
  std::string problem;
  std::error_code error;
  if (!FileFor(folder, "any", L"", any, problem)) return names;
  for (const auto& f : std::filesystem::directory_iterator(any.parent_path(), error))
    if (const std::wstring name = f.path().stem().wstring(); f.path().extension() == (std::string(folder) == "takes" ? L".take" : L".path") &&
                                                             std::all_of(name.begin(), name.end(), [](wchar_t c) { return c < 128; }))
      std::transform(name.begin(), name.end(), std::back_inserter(names.emplace_back()), [](wchar_t c) { return static_cast<char>(c); });
  std::sort(names.begin(), names.end());
  return names;
}

bool Command(PPCContext& ctx, const std::string& line, std::string& reply) {
  std::istringstream in(line);
  std::string word, sub;
  in >> word;
  std::string problem;
  bool ok = true;
  const auto number = [&](auto& v) { return static_cast<bool>(in >> v); };
  const auto name = [&] {
    std::string rest;
    std::getline(in >> std::ws, rest);
    return rest;
  };
  int n = 0;
  double t = 0;
  if (word == "rec") {
    if (!number(n)) problem = "say rec 0 or 1";
    else if (n) ok = StartRecording(ctx, problem);
    else g_recording = false;
  } else if (word == "play") {
    if (!number(n)) problem = "say play 0 or 1";
    else if (n) ok = StartPlayback(ctx, problem);
    else g_playing = false;
  } else if (word == "pause") {
    if (number(n)) g_paused = n != 0;
    else problem = "say pause 0 or 1";
  } else if (word == "loop") {
    if (number(n)) g_loop = n != 0;
    else problem = "say loop 0 or 1";
  } else if (word == "usepath") {
    if (number(n)) g_use_path = n != 0;
    else problem = "say usepath 0 or 1";
  } else if (word == "seek") {
    if (!g_playing) problem = "nothing is playing";
    else if (number(t)) g_clock = std::clamp(t, 0.0, g_take.length());
    else problem = "say seek and a time in seconds";
  } else if (word == "rate") {
    float r = 0;
    if (number(r) && r >= -4 && r <= 4) g_rate = r;
    else problem = "rate is -4 to 4";
  } else if (word == "take") {
    in >> sub;
    std::filesystem::path file;
    ok = FileFor("takes", name(), L".take", file, problem);
    if (ok && sub == "save") ok = g_take.Save(file, problem);
    else if (ok && sub == "load") {
      if (g_playing || g_recording) problem = "Stop the take before loading another.";
      else ok = g_take.Load(file, problem);
    } else if (ok) problem = "say take save or take load";
  } else if (word == "path") {
    in >> sub;
    std::filesystem::path file;
    if (sub == "save") ok = FileFor("paths", name(), L".path", file, problem) && SavePath(file, problem);
    else if (sub == "load") ok = FileFor("paths", name(), L".path", file, problem) && LoadPath(file, problem);
    else if (sub == "clear") g_path.Clear();
    else if (sub == "undo") problem = g_path.Undo() ? "" : "nothing to undo";
    else if (sub == "redo") problem = g_path.Redo() ? "" : "nothing to redo";
    else if (sub == "show") {
      reply = g_path.Save();
      return true;
    } else {
      Rules r = g_path.rules();
      std::string v;
      if (sub == "look") ok = number(r.look_offset.x) && number(r.look_offset.y) && number(r.look_offset.z);
      else {
        in >> v;
        ok = sub == "aim" ? v == "free" || v == "lookat" : sub == "frame" && (v == "world" || v == "follow");
        if (sub == "aim") r.aim = v == "lookat" ? Aim::LookAt : Aim::Free;
        if (sub == "frame") r.frame = v == "follow" ? Frame::Follow : Frame::World;
      }
      if (ok && r.frame != g_path.rules().frame && !g_path.keys().empty() && !g_take.frames()) problem = "Open the take first. The keys need it to know where the skater is.";
      else if (ok) ChangeRules(r);
      else problem = "path save, load, clear, undo, redo, show, aim free|lookat, frame world|follow, look x y z";
    }
  } else if (word == "key") {
    in >> sub;
    if (sub == "set") {
      // The view on screen becomes a key at the playhead.
      const camera::Shot s = camera::Current();
      Key k{g_clock, s.position, s.angles, s.fov, Ease::Smooth};
      for (const Key& old : g_path.keys())
        if (std::fabs(old.time - k.time) < 0.01) k.ease = old.ease;
      std::string ease;
      if (!g_playing) problem = "Play or pause a take first; keys sit on its timeline.";
      else if ((in >> ease) && !ParseEase(ease, k.ease)) problem = "ease is smooth, linear, in, out, inout or hold";
      else {
        if (g_path.rules().frame == Frame::Follow) k.position = k.position - g_pose.root();
        g_path.Set(k);
      }
    } else if (sub == "update") {
      const camera::Shot s = camera::Current();
      if (!number(n) || n < 0 || n >= static_cast<int>(g_path.keys().size())) problem = "there is no such key";
      else {
        Key k = g_path.keys()[n];
        k.position = g_path.rules().frame == Frame::Follow ? s.position - g_pose.root() : s.position;
        k.angles = s.angles;
        k.fov = s.fov;
        g_path.Edit(n, k);
      }
    } else if (sub == "del") {
      if (!number(n) || !g_path.Remove(n)) problem = "there is no such key";
    } else if (sub == "move") {
      if (!number(n) || !number(t) || t < 0 || !g_path.Move(n, t)) problem = "that key cannot go there";
    } else if (sub == "ease") {
      std::string ease;
      Key k;
      if (!number(n) || n < 0 || n >= static_cast<int>(g_path.keys().size())) problem = "there is no such key";
      else if (k = g_path.keys()[n]; !(in >> ease) || !ParseEase(ease, k.ease)) problem = "ease is smooth, linear, in, out, inout or hold";
      else g_path.Edit(n, k);
    } else problem = "key set, update, del, move or ease";
  } else {
    return false;
  }
  reply = !ok || !problem.empty() ? "error: " + problem : Describe();
  return true;
}



bool WantsPad() { return g_playing; }

void BeforeDraw(PPCContext& ctx, const camera::Shot& title, float game_seconds, float real_seconds) {
  g_shown = false;
  if ((g_recording || g_playing) && !skater::Alive()) {
    g_recording = g_playing = false;
    g_note = "The skater changed, so Dolly stopped.";
  }
  if (g_recording && game_seconds > 0) {
    if (g_take.frames()) g_clock += game_seconds;
    Pose p;
    if (skater::Read(p)) {
      p.eye = title.position;
      p.view = ToBasis(title.angles);
      p.fov = title.fov;
      if (!g_take.Add(g_clock, p)) {
        g_recording = false;
        g_note = "Recording stopped: the take is as long as it can be.";
      }
    }
  }
  if (!g_playing) {
    camera::Begin(nullptr);
    return;
  }
  if (!g_paused) g_clock += real_seconds * g_rate;
  const double length = g_take.length();
  if (g_clock > length || g_clock < 0) {
    if (g_loop && length > 0) g_clock = std::fmod(std::fmod(g_clock, length) + length, length);
    else g_clock = std::clamp(g_clock, 0.0, length);
  }
  g_take.At(g_clock, g_pose);
  camera::Shot shot = ToShot(g_pose.eye, g_pose.view, g_pose.fov);
  Sample s;
  if (g_use_path && g_path.Evaluate(g_clock, g_pose.root(), s)) shot = ToShot(s.position, s.basis, s.fov);
  camera::Begin(&shot);
  skater::Show(ctx, g_pose);
  g_shown = true;
}

void AfterDraw(PPCContext& ctx) {
  camera::End();
  if (g_shown) skater::PutBack(ctx);
}

void Leave() { g_recording = g_playing = false; }
}  // namespace dolly::director
