#include "plugin/director.h"

#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <utility>

#include "core/path.h"
#include "core/roster.h"
#include "core/take.h"
#include "plugin/crowd.h"
#include "plugin/guest.h"
#include "plugin/level.h"
#include "plugin/looks.h"
#include "plugin/skater.h"

namespace dolly::director {
namespace {
Take g_take;
Path g_path;
Pose g_pose;
bool g_recording = false, g_playing = false, g_paused = false, g_loop = true, g_use_path = true, g_shown = false;
bool g_cinematic = false;  // the path once, from its first key to its last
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
  g_take.board = skater::Board();
  g_take.place = level::Here();
  if (const int who = level::Who(ctx); who >= 0) g_take.skater = kSkaters[who].key;
  g_clock = 0;
  g_recording = true;
  crowd::StartRecording();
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
  g_take.board = skater::Board();
  g_take.GuessBoard();
  g_playing = true;
  g_paused = g_cinematic = false;
  g_clock = 0;
  g_note.clear();
  return true;
}

const char* Ending(std::string_view folder) { return folder == "takes" ? ".take" : folder == "paths" ? ".path" : folder == "looks" ? ".look" : ".cube"; }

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

std::string Spoken(std::string place) {
  constexpr const char* names[][2] = {{"z_houses", "Suburbia"}, {"z_cretepark", "Skate Park"}, {"z_shops", "Main Street"}, {"z_center", "Capitol"}, {"z_citypark", "City Park"}, {"z_ghetto", "Slums"},
                                      {"z_funpark", "Fun Park"}, {"z_cartoon", "Fun Park"}, {"z_factory", "Factory"}, {"z_parking", "Hill Top"}, {"z_inschool", "School"}, {"z_outschool", "School"}};
  for (const auto& n : names)
    if (!_stricmp(place.c_str(), n[0])) return n[1];
  if (place.rfind("Z_", 0) == 0 || place.rfind("z_", 0) == 0) place.erase(0, 2);
  std::replace(place.begin(), place.end(), '_', ' ');
  return place;
}

std::string Describe() {
  char text[512];
  std::snprintf(text, sizeof text, "%s clock %.4f length %.4f frames %zu parts %zu mb %.1f rate %.3f paused %d loop %d path %d keys %zu aim %s frame %s%s%s",
                g_recording ? "recording" : g_playing ? "playing" : "idle", g_clock, g_take.length(), g_take.frames(), g_take.parts(), g_take.bytes() / 1048576.0, g_rate, g_paused,
                g_loop, g_use_path, g_path.keys().size(), g_path.rules().aim == Aim::LookAt ? "lookat" : "free",
                g_path.rules().frame == Frame::Follow ? "follow" : "world", g_note.empty() ? "" : " note ", g_note.c_str());
  return text;
}

Status Get() { return {g_recording, g_playing, g_paused, g_loop, g_use_path, g_playing && g_cinematic, g_clock, g_take.length(), g_take.frames(), g_rate, &g_path, g_note}; }

std::filesystem::path Folder() {
#ifdef DOLLY_DEV
  // Tests keep away from the user's own files.
  if (wchar_t other[MAX_PATH]; GetEnvironmentVariableW(L"DOLLY_FOLDER", other, MAX_PATH)) return other;
#endif
  PWSTR base = nullptr;
  std::filesystem::path out;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &base))) out = std::filesystem::path(base) / L"Project8Dolly";
  CoTaskMemFree(base);
  return out;
}

// On a thread of its own, because Windows may take its time.
void OpenFolder(const std::filesystem::path& folder, const std::filesystem::path& chosen) {
  const HANDLE thread = CreateThread(nullptr, 0, [](void* p) -> DWORD {
    const std::unique_ptr<std::pair<std::wstring, std::wstring>> at(static_cast<std::pair<std::wstring, std::wstring>*>(p));
    if (at->second.empty()) ShellExecuteW(nullptr, L"open", at->first.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    else ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + at->second + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
    return 0;
  }, new std::pair<std::wstring, std::wstring>(folder.wstring(), chosen.wstring()), 0, nullptr);
  if (thread) CloseHandle(thread);
}

// Files live in the user's own data folder, under plain names.
bool FileFor(const char* folder, const std::string& name, std::filesystem::path& out, std::string& problem) {
  // Whatever Windows takes as a plain name: files from other people have brackets and dots in theirs.
  const auto good = [](unsigned char c) { return c >= 32 && c < 127 && !std::strchr("\\/:*?\"<>|", c); };
  if (name.empty() || name.size() > 120 || !std::all_of(name.begin(), name.end(), good) || name.front() == ' ' || name.front() == '.' || name.back() == ' ' || name.back() == '.') {
    problem = "Use a name of letters, numbers, spaces, - and _.";
    return false;
  }
  out = Folder();
  if (out.empty()) {
    problem = "The data folder could not be found.";
    return false;
  }
  out /= folder;
  std::error_code error;
  std::filesystem::create_directories(out, error);
  out /= name + Ending(folder);
  return true;
}

// Into the Recycle Bin, so that a slip can be undone.
bool Discard(const std::filesystem::path& file) {
  std::wstring from = file.wstring();
  from.push_back(0);  // a list of one, ended by an empty name
  SHFILEOPSTRUCTW op{};
  op.wFunc = FO_DELETE;
  op.pFrom = from.c_str();
  op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
  std::error_code error;
  return !SHFileOperationW(&op) && !op.fAnyOperationsAborted && !std::filesystem::exists(file, error);
}

Take::Label About(const std::string& take) {
  Take::Label label;
  std::filesystem::path file;
  std::string problem;
  if (FileFor("takes", take, file, problem)) Take::Peek(file, label);
  return label;
}

std::string AddFiles(void* window) {
  std::vector<wchar_t> picked(32768);
  OPENFILENAMEW ask{};
  ask.lStructSize = sizeof ask;
  ask.hwndOwner = static_cast<HWND>(window);
  ask.lpstrFilter = L"Dolly files\0*.take;*.path;*.look;*.cube\0";
  ask.lpstrTitle = L"Add files to Dolly";
  ask.lpstrFile = picked.data();
  ask.nMaxFile = static_cast<DWORD>(picked.size());
  ask.Flags = OFN_EXPLORER | OFN_ALLOWMULTISELECT | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
  if (!GetOpenFileNameW(&ask)) return {};
  // One file with its folder, or the folder and then the names.
  std::vector<std::filesystem::path> files;
  const std::filesystem::path first = picked.data();
  for (const wchar_t* next = picked.data() + first.native().size() + 1; *next; next += std::wcslen(next) + 1) files.push_back(first / next);
  if (files.empty()) files.push_back(first);
  int added = 0;
  std::string last, refused;
  for (const std::filesystem::path& from : files) {
    std::string name, problem;
    for (const wchar_t c : from.stem().wstring()) name += c < 128 && (std::isalnum(static_cast<int>(c)) || c == L' ' || c == L'-' || c == L'_') ? static_cast<char>(c) : '_';
    name = name.substr(0, 60);
    while (!name.empty() && name.front() == ' ') name.erase(0, 1);
    while (!name.empty() && name.back() == ' ') name.pop_back();
    if (name.empty()) name = "file";
    const char* folder = nullptr;
    for (const char* f : {"takes", "paths", "looks", "luts"})
      if (!_wcsicmp(from.extension().c_str(), std::filesystem::path(Ending(f)).c_str())) folder = f;
    std::filesystem::path to;
    std::error_code error;
    Take::Label label;
    bool ok = folder && (std::string_view(folder) != "takes" || Take::Peek(from, label));
    for (int i = 1; ok && i < 1000; ++i) {
      last = i == 1 ? name : name + " " + std::to_string(i);
      ok = FileFor(folder, last, to, problem);
      // Never over one that is there.
      if (ok && std::filesystem::copy_file(from, to, std::filesystem::copy_options::none, error)) break;
      if (ok && !std::filesystem::exists(to)) ok = false;
    }
    if (ok) ++added;
    else refused = name;
  }
  if (!refused.empty()) return "\"" + refused + "\" could not be added. It is not a Dolly file, or it is damaged.";
  return added == 1 ? "Added " + last + "." : "Added " + std::to_string(added) + " files.";
}

bool WriteFile(const std::filesystem::path& file, const std::string& text) {
  std::filesystem::path part = file;
  part += L".part";
  {
    std::ofstream out(part, std::ios::binary | std::ios::trunc);
    out << text;
    out.flush();
    if (!out) return false;
  }
  std::error_code error;
  std::filesystem::rename(part, file, error);
  return !error;
}
bool ReadFile(const std::filesystem::path& file, std::string& text) {
  std::ifstream in(file, std::ios::binary);
  if (!in) return false;
  std::ostringstream all;
  all << in.rdbuf();
  text = all.str();
  return true;
}

bool SkaterAt(PPCContext& ctx, Vec3& out) {
  if (g_playing) return out = g_pose.root(), true;
  static int wait = 0;  // looking for the skater is not for every frame
  std::string problem;
  Pose p;
  if (!skater::Alive() && (wait = (wait + 1) % 30) != 1) return false;
  if ((!skater::Alive() && !skater::Find(ctx, problem)) || !skater::Read(ctx, p)) return false;
  out = p.root();
  return true;
}

bool PathFocus(float usual, float& out) {
  Sample s;
  if (!g_playing || !g_use_path || camera::Free() || std::none_of(g_path.keys().begin(), g_path.keys().end(), [](const Key& k) { return k.focus > 0; }) ||
      !g_path.Evaluate(g_clock, g_pose.root(), s))
    return false;
  // Focus moves evenly the way a hand on the ring does: in steps of nearness, not of metres.
  const float a = 1 / std::max(s.focus > 0 ? s.focus : usual, 0.1f), b = 1 / std::max(s.focus_next > 0 ? s.focus_next : usual, 0.1f);
  out = 1 / (a + (b - a) * s.focus_share);
  return true;
}

std::vector<std::string> Names(const char* folder) {
  std::vector<std::string> names;
  std::filesystem::path any;
  std::string problem;
  std::error_code error;
  if (!FileFor(folder, "any", any, problem)) return names;
  for (const auto& f : std::filesystem::directory_iterator(any.parent_path(), error))
    if (const std::wstring name = f.path().stem().wstring(); f.path().extension() == Ending(folder) &&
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
    else if (n) {
      if (ok = StartPlayback(ctx, problem); ok)
        if (const std::string here = level::Here(); !g_take.place.empty() && !here.empty() && Spoken(here) != Spoken(g_take.place))
          return reply = "note: This take is from " + Spoken(g_take.place) + ", and you are in " + Spoken(here) + ". If the place looks empty, open it from the main menu, and Dolly takes you there.", true;
    } else g_playing = false;
  } else if (word == "cinematic") {
    // Whoever starts it puts the free camera away, and takes the picture back when it ends.
    if (g_path.keys().size() < 2) problem = "Add two keys or more first, then play them as a cinematic.";
    else if (g_path.keys().front().time >= g_take.length() && g_take.frames()) problem = "The path starts after the take ends.";
    else if (g_recording) problem = "Stop recording first.";
    else if (ok = StartPlayback(ctx, problem); ok) g_cinematic = g_use_path = true, g_clock = g_rate < 0 ? g_path.keys().back().time : g_path.keys().front().time;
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
    else if (number(t)) g_clock = std::clamp(t, 0.0, g_take.length()), g_cinematic = false;
    else problem = "say seek and a time in seconds";
  } else if (word == "rate") {
    float r = 0;
    if (number(r) && r >= -4 && r <= 4) g_rate = r;
    else problem = "rate is -4 to 4";
  } else if (word == "discard") {
    in >> sub;
    std::filesystem::path file;
    std::error_code none;
    if (sub != "takes" && sub != "paths" && sub != "looks") problem = "discard takes, paths or looks, and a name";
    else if (ok = FileFor(sub.c_str(), name(), file, problem); ok && !std::filesystem::exists(file, none)) problem = "There is no such file any more.";
    else if (ok && !Discard(file)) problem = "It could not be put into the Recycle Bin.";
  } else if (word == "take") {
    in >> sub;
    std::filesystem::path file;
    if (sub == "close") {
      if (g_recording) problem = "Stop recording first.";
      else g_playing = false, g_take.Clear(), crowd::Forget(), g_clock = 0;
      reply = problem.empty() ? Describe() : "error: " + problem;
      return true;
    }
    ok = FileFor("takes", name(), file, problem);
    if (ok && sub == "save") ok = g_take.Save(file, problem);
    else if (ok && sub == "load") {
      if (g_playing || g_recording) problem = "Stop the take before loading another.";
      else if (ok = g_take.Load(file, problem); ok) crowd::Forget();
    } else if (ok) problem = "say take save or take load";
  } else if (word == "path") {
    in >> sub;
    std::filesystem::path file;
    if (sub == "save") ok = FileFor("paths", name(), file, problem) && (WriteFile(file, g_path.Save()) || (problem = "The camera path could not be saved.", false));
    else if (sub == "load") {
      std::string text;
      ok = FileFor("paths", name(), file, problem) && (ReadFile(file, text) || (problem = "The camera path could not be opened.", false)) && g_path.Load(text, problem);
    }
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
      else if (ok) {
        // A take that has not played yet does not know which parts are the board, and where he is hangs on that next to a mend.
        if (std::string none; !g_take.board && g_take.frames() && skater::Find(ctx, none) && skater::Skeleton() == g_take.skeleton) g_take.board = skater::Board();
        ChangeRules(r);
      }
      else problem = "path save, load, clear, undo, redo, show, aim free|lookat, frame world|follow, look x y z";
    }
  } else if (word == "key") {
    in >> sub;
    if (sub == "set") {
      // The view on screen becomes a key at the playhead.
      const camera::Shot s = camera::Current();
      Key k{g_clock, s.position, s.angles, s.fov, Ease::Smooth};
      for (const Key& old : g_path.keys())
        if (std::fabs(old.time - k.time) < 0.01) k.ease = old.ease, k.focus = old.focus;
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
    } else if (sub == "view") {
      // Flies on from a key's own view.
      Sample s;
      Pose p;
      if (!number(n) || n < 0 || n >= static_cast<int>(g_path.keys().size())) problem = "there is no such key";
      else if (t = g_path.keys()[n].time; g_take.At(t, p) && g_path.Evaluate(t, p.root(), s)) camera::Place(ToShot(s.position, s.basis, s.fov));
    } else if (sub == "move") {
      if (!number(n) || !number(t) || t < 0 || !g_path.Move(n, t)) problem = "that key cannot go there";
    } else if (sub == "focus") {
      Key k;
      float f = 0;
      if (!number(n) || n < 0 || n >= static_cast<int>(g_path.keys().size())) problem = "there is no such key";
      else if (k = g_path.keys()[n]; !number(f) || !(f >= 0 && f <= 1000)) problem = "focus is a distance in metres, or 0 for what the look says";
      else k.focus = f, g_path.Edit(n, k);
    } else if (sub == "ease") {
      std::string ease;
      Key k;
      if (!number(n) || n < 0 || n >= static_cast<int>(g_path.keys().size())) problem = "there is no such key";
      else if (k = g_path.keys()[n]; !(in >> ease) || !ParseEase(ease, k.ease)) problem = "ease is smooth, linear, in, out, inout or hold";
      else g_path.Edit(n, k);
    } else problem = "key set, update, view, del, move, focus or ease";
  } else {
    return false;
  }
  reply = !ok || !problem.empty() ? "error: " + problem : Describe();
  return true;
}



bool WantsPad() { return g_playing; }

bool Again(PPCContext& ctx, bool sure) {
  if (!g_playing || (!sure && skater::Alive())) return true;
  PutBack(ctx);
  std::string problem;
  if (skater::Find(ctx, problem) && skater::Skeleton() == g_take.skeleton) return true;
  g_playing = false;
  g_note = "This skater is built differently, so the take cannot play here.";
  return false;
}

void Stop() {
  if (!g_recording && !g_playing) return;
  g_recording = g_playing = g_cinematic = false;
}

bool Watch() {
  if ((!g_recording && !g_playing) || skater::Alive()) return true;
  g_recording = g_playing = false;
  g_note = "The skater is not there any more, so Dolly stopped.";
  return false;
}

void BeforeDraw(PPCContext& ctx, const camera::Shot& title, float game_seconds, float real_seconds) {
  PutBack(ctx);
  Watch();
  if (g_recording && game_seconds > 0) {
    if (g_take.frames()) g_clock += game_seconds;
    Pose p;
    if (skater::Read(ctx, p) && std::all_of(p.parts.begin(), p.parts.end(), Finite)) {
      p.eye = title.position;
      p.view = ToBasis(title.angles);
      p.fov = title.fov;
      if (!g_take.Add(g_clock, p)) {
        g_recording = false;
        g_note = "Recording stopped: the take is as long as it can be.";
      } else {
        crowd::Record(ctx, g_take, g_clock);
      }
    }
  }
  if (!g_playing) {
    crowd::EndPlaying(ctx);
    camera::Begin(nullptr);
    return;
  }
  if (!g_paused) g_clock += real_seconds * g_rate;
  const double length = g_take.length();
  if (g_cinematic) {
    const double from = g_path.keys().empty() ? 0 : g_path.keys().front().time, to = g_path.keys().empty() ? 0 : std::min(g_path.keys().back().time, length);
    if (!g_paused && (g_rate < 0 ? g_clock <= from : g_clock >= to)) g_paused = true, g_cinematic = false, g_clock = std::clamp(g_clock, from, std::max(from, to));
  }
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
  crowd::Show(ctx, g_take, g_clock);
  g_shown = true;
}

void AfterDraw(PPCContext&) { camera::End(); }

void PutBack(PPCContext& ctx) {
  if (std::exchange(g_shown, false)) skater::PutBack(ctx), crowd::PutBack(ctx);
}

void Leave(PPCContext& ctx) {
  PutBack(ctx);
  g_recording = g_playing = false;
  crowd::EndPlaying(ctx);
}
}  // namespace dolly::director
