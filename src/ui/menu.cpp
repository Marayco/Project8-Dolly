#include "ui/menu.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h"
#include "plugin/camera.h"
#include "plugin/director.h"
#include "ui/style.h"

namespace dolly::ui {
namespace {
std::string g_said, g_last_note;
ULONGLONG g_said_until = 0;
int g_key = -1;         // the chosen key
double g_key_time = 0;  // and its time, which finds it again when the order changes
int g_dragging = -1;
double g_drag_time = 0;
enum Tab { kCameraTab, kPathTab, kGameTab, kFilesTab, kTabs };
int g_tab = kCameraTab;
bool g_scrubbing = false, g_fresh = true;
bool g_refresh = true;  // the lists of saved files
float g = 1;            // interface scale
float g_up = 0;         // the bars have come in, 0 to 1
float g_out = 0;        // the list has come in, 0 to 1

std::string Format(const char* format, auto... values) {
  char text[256];
  std::snprintf(text, sizeof text, format, values...);
  return text;
}
std::string Clock(double t) { return Format("%d:%05.2f", static_cast<int>(t) / 60, std::fmod(t, 60.0)); }
float Ease(float t) { return 1 - (1 - t) * (1 - t) * (1 - t); }
void Pick(const std::vector<Key>& keys, double time, double within = 1e-4) {
  g_key = -1;
  for (int i = 0; i < static_cast<int>(keys.size()); ++i)
    if (std::fabs(keys[i].time - time) < within) g_key = i, g_key_time = keys[i].time;
}
ImVec2 Screen() { return ImGui::GetIO().DisplaySize; }

constexpr ImGuiWindowFlags kBare = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoFocusOnAppearing;
ImDrawList* Begin(const char* name, ImVec2 at, ImVec2 size, bool usable) {
  ImGui::SetNextWindowPos(at);
  ImGui::SetNextWindowSize(size);
  ImGui::Begin(name, nullptr, kBare | (usable ? 0 : ImGuiWindowFlags_NoInputs));
  return ImGui::GetWindowDrawList();
}

constexpr float kMargin = 60;  // everything starts and ends this far from the sides
constexpr float kInset = 20;   // and words this far into a row

// ---- the rows of the list, like the ones on the game's own selection screens
constexpr float kRowHeight = 40, kGap = 3, kText = 25;
constexpr float kListWidth = 480;
struct Row {
  ImVec2 a, b;
  bool pressed = false, hovered = false, held = false, started = false;
  float middle = 0;
  ImDrawList* list = nullptr;
};
Row Strip(const char* id, bool lit, bool clickable = true) {
  Row r;
  r.list = ImGui::GetWindowDrawList();
  r.a = ImGui::GetCursorScreenPos();
  r.b = {r.a.x + ImGui::GetContentRegionAvail().x, r.a.y + std::round(kRowHeight * g)};
  r.middle = (r.a.y + r.b.y) / 2;
  if (clickable) {
    ImGui::SetNextItemAllowOverlap();
    r.pressed = ImGui::InvisibleButton(id, {r.b.x - r.a.x, r.b.y - r.a.y});
    r.hovered = ImGui::IsItemHovered();
    r.held = ImGui::IsItemActive();
    r.started = ImGui::IsItemActivated();
  } else {
    ImGui::Dummy({r.b.x - r.a.x, r.b.y - r.a.y});
  }
  ImGui::Dummy({0, std::round(kGap * g)});
  Paint(r.list, art::kRow, r.a, r.b, lit ? kDeepRed : r.hovered ? IM_COL32_WHITE : IM_COL32(226, 226, 226, 240));
  if (r.hovered && !lit) r.list->AddRectFilled(r.a, {r.a.x + std::round(5 * g), r.b.y}, kRed);
  return r;
}
float Inset(const Row& r) { return r.a.x + (kInset + (r.hovered ? 4 : 0)) * g; }
void Label(const Row& r, const char* text, ImU32 colour = kInk) { Write(r.list, Inset(r), r.middle, kText * g, colour, text); }

// The number fills the row from the left, the way paint would. Double-click puts back the usual value.
bool Slider(const char* label, float& value, float low, float high, float usual, const std::string& shown) {
  const Row r = Strip(label, false);
  bool changed = false;
  const auto place = [&](float v) { return std::round(r.a.x + std::clamp((v - low) / (high - low), 0.f, 1.f) * (r.b.x - r.a.x)); };
  if (r.held && ImGui::GetIO().MouseClickedLastCount[0] < 2 && (r.started || ImGui::GetIO().MouseDelta.x != 0)) {
    const float share = std::clamp((ImGui::GetIO().MousePos.x - r.a.x) / (r.b.x - r.a.x), 0.f, 1.f);
    value = low + share * (high - low);
    changed = true;
  }
  if (r.hovered && ImGui::IsMouseDoubleClicked(0)) value = usual, changed = true;
  // What can go both ways is filled from its middle.
  const float cut = place(value), zero = low < 0 && high > 0 ? place(0) : r.a.x, from = std::min(cut, zero), to = std::max(cut, zero);
  const auto words = [&](ImU32 colour) {
    Label(r, label, colour);
    Write(r.list, r.b.x - kInset * g, r.middle, kText * g, colour, shown, Align::Right);
  };
  words(kInk);
  const float mark = place(usual);
  r.list->AddRectFilled({mark - g, r.b.y - 7 * g}, {mark + g, r.b.y}, ImGui::GetColorU32(IM_COL32(0, 34, 46, 120)));
  if (to > from) {
    r.list->PushClipRect({from, r.a.y}, {to, r.b.y}, true);
    Paint(r.list, art::kRow, r.a, r.b, r.hovered ? IM_COL32(74, 104, 168, 255) : IM_COL32(60, 86, 142, 255));
    words(kLight);
    r.list->PopClipRect();
  }
  r.list->AddRectFilled({cut - std::round(1.5f * g), r.a.y - g}, {cut + std::round(1.5f * g), r.b.y + g}, ImGui::GetColorU32(kInk));
  return changed;
}

// One of a few, side by side. Returns the one that was clicked, or -1.
int Choice(const char* label, const char* const* names, int count, int chosen) {
  const Row r = Strip(label, false, false);
  Label(r, label);
  int picked = -1;
  const float pad = 17 * g, size = kText * g;
  float x = r.b.x - (kInset - pad / g) * g;
  for (int i = count - 1; i >= 0; --i) {
    const float w = Width(size, names[i]) + 2 * pad;
    x -= w;
    ImGui::PushID(i);
    const ImVec2 keep = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos({x, r.a.y});
    if (ImGui::InvisibleButton(label, {w, r.b.y - r.a.y})) picked = i;
    const bool over = ImGui::IsItemHovered();
    ImGui::SetCursorScreenPos(keep);
    ImGui::PopID();
    if (i == chosen) PaintLong(r.list, art::kSwatch, {x, r.a.y + 2 * g}, {x + w, r.b.y - 2 * g}, kRed);
    Write(r.list, x + w / 2, r.middle, size, i == chosen ? kLight : over ? kRed : kInk, names[i], Align::Middle);
  }
  ImGui::Dummy({});
  return picked;
}

bool Switch(const char* label, bool on, const char* yes, const char* no, const char* key = nullptr) {
  const Row r = Strip(label, on);
  Label(r, label, on ? kLight : kInk);
  if (key) Keys(r.list, Inset(r) + Width(kText * g, label) + 12 * g, r.middle, 17 * g, key);
  Write(r.list, r.b.x - kInset * g, r.middle, kText * g, on ? kLight : kInk, on ? yes : no, Align::Right);
  return r.pressed;
}

bool Action(const char* label, ImU32 colour = kInk) {
  const Row r = Strip(label, false);
  Label(r, label, colour);
  const float x = r.b.x - kInset * g, t = 6 * g;
  r.list->AddTriangleFilled({x, r.middle}, {x - t * 1.3f, r.middle + t}, {x - t * 1.3f, r.middle - t}, ImGui::GetColorU32(r.hovered ? kRed : colour));
  return r.pressed;
}

// Steps through more choices than fit side by side.
int Stepper(const char* label, const char* const* names, int count, int chosen) {
  const Row r = Strip(label, false);
  Label(r, label);
  const float right = r.b.x - kInset * g, left = r.b.x - 236 * g, t = 6 * g, mouse = ImGui::GetIO().MousePos.x;
  const bool back = r.hovered && mouse < (left + right) / 2, on = r.hovered && !back;
  r.list->AddTriangleFilled({left, r.middle}, {left + t * 1.3f, r.middle - t}, {left + t * 1.3f, r.middle + t}, ImGui::GetColorU32(back ? kRed : kInk));
  r.list->AddTriangleFilled({right, r.middle}, {right - t * 1.3f, r.middle + t}, {right - t * 1.3f, r.middle - t}, ImGui::GetColorU32(on ? kRed : kInk));
  Write(r.list, (left + right) / 2, r.middle, kText * g, kInk, names[chosen], Align::Middle);
  return r.pressed ? (chosen + (back ? count - 1 : 1)) % count : -1;
}

// Room for something typed at the right of a row.
void Field(const Row& r, float from, float to) {
  const float size = kText * g;
  ImGui::PushFont(nullptr, kText);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {0, std::floor((r.b.y - r.a.y - size) / 2 + 1.5f * g)});
  ImGui::SetCursorScreenPos({from, r.a.y});
  ImGui::SetNextItemWidth(to - from);
}
void EndField(const Row& r, float from, float to, ImVec2 back) {
  const bool active = ImGui::IsItemActive(), over = ImGui::IsItemHovered();
  r.list->AddRectFilled({from, r.b.y - 6 * g}, {to, r.b.y - (active ? 3.5f : 4.5f) * g}, ImGui::GetColorU32(active || over ? kRed : IM_COL32(0, 34, 46, 90)));
  ImGui::PopStyleVar();
  ImGui::PopFont();
  ImGui::SetCursorScreenPos(back);
  ImGui::Dummy({});
}

void Title(const char* text) {
  ImDrawList* list = ImGui::GetWindowDrawList();
  const ImVec2 a = ImGui::GetCursorScreenPos();
  const float h = std::round(50 * g), w = ImGui::GetContentRegionAvail().x;
  PaintLong(list, art::kHeader, {a.x - 14 * g, a.y}, {a.x + w + 100 * g, a.y + h}, kMaroon, 0.1f, 0.6f);
  Write(list, a.x + kInset * g, a.y + h / 2, 38 * g, kLight, text);
  ImGui::Dummy({w, h + std::round(6 * g)});
}
void Section(const char* text) {
  const ImVec2 a = ImGui::GetCursorScreenPos();
  const float h = std::round(38 * g);
  Write(ImGui::GetWindowDrawList(), a.x + kInset * g, a.y + h * 0.56f, 28 * g, kRust, text);
  ImGui::Dummy({1, h});
}
void Hint(const char* text) {
  const float size = 23 * g, wide = ImGui::GetContentRegionAvail().x - 2 * kInset * g;
  const ImVec2 a = ImGui::GetCursorScreenPos();
  ImGui::GetWindowDrawList()->AddText(nullptr, size, {a.x + kInset * g, a.y + 6 * g}, ImGui::GetColorU32(kInk), text, nullptr, wide);
  ImGui::Dummy({1, ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, wide, text).y + 14 * g});
}

// ---- what each tab holds
int View(const director::Status& d) { return camera::Free() ? 1 : d.playing && d.use_path && !d.path->keys().empty() ? 2 : 0; }

void CameraList(const Stage& s, const director::Status& d) {
  Title("CAMERA");
  const char* const views[] = {"Game", "Free", "Path"};
  const int picked = Choice("View", views, 3, View(d));
  if (picked == 0) Run(s, "free 0"), Run(s, "usepath 0");
  if (picked == 1) Run(s, "free 1");
  if (picked == 2) {
    if (d.path->keys().empty()) Say("There is no camera path yet. Add keys first.");
    else if (d.recording) Say("Stop recording first. [F11]");
    else if (Run(s, "usepath 1") && (d.playing || Run(s, "play 1"))) Run(s, "free 0");
  }
  camera::Shot shot = camera::Current();
  ImGui::BeginDisabled(!camera::Free());
  bool moved = Slider("Field of view", shot.fov, 5, 140, 60, Format("%.0f\xC2\xB0", shot.fov));
  float roll = std::remainder(shot.angles.roll, 2 * kPi) * 180 / kPi;
  if (std::fabs(roll) < 0.05f) roll = 0;
  if (Slider("Roll", roll, -90, 90, 0, Format("%.1f\xC2\xB0", roll))) shot.angles.roll = roll * kPi / 180, moved = true;
  if (moved) camera::Place(shot);
  ImGui::EndDisabled();
  float speed = std::sqrt(s.fly_speed);  // finer at the slow end
  if (Slider("Flying speed", speed, std::sqrt(0.5f), std::sqrt(40.f), std::sqrt(6.f), Format("%.1f m/s", s.fly_speed))) Run(s, Format("flyspeed %.3f", speed * speed));
}

void PathList(const Stage& s, const director::Status& d) {
  Title("CAMERA PATH");
  const Rules& rules = d.path->rules();
  const char* const aims[] = {"As filmed", "At the skater"};
  if (const int p = Choice("Aim", aims, 2, rules.aim == Aim::LookAt); p >= 0) Run(s, p ? "path aim lookat" : "path aim free");
  if (rules.aim == Aim::LookAt) {
    // One step to undo for a whole drag.
    static float height = 1;
    static bool dragging = false;
    if (!dragging) height = rules.look_offset.y;
    Slider("Look height", height, -1, 3, 1, Format("%.2f m", height));
    const bool held = ImGui::IsMouseDown(0) && std::fabs(height - rules.look_offset.y) > 1e-4f;
    if (!held && std::fabs(height - rules.look_offset.y) > 1e-4f) Run(s, Format("path look %.3f %.3f %.3f", rules.look_offset.x, height, rules.look_offset.z));
    dragging = held;
  }
  const char* const frames[] = {"The world", "The skater"};
  if (const int p = Choice("Moves with", frames, 2, rules.frame == Frame::Follow); p >= 0) Run(s, p ? "path frame follow" : "path frame world");

  const auto& keys = d.path->keys();
  if (g_key < 0) {
    Section(keys.empty() ? "NO KEYS YET" : Format("%zu KEYS", keys.size()).c_str());
    Hint(!d.frames ? "Record a line with F11 first. Then film it: pick a moment on the timeline, fly to your shot and press K."
         : keys.empty() ? "Pick a moment on the timeline, fly to your shot and press K. Two keys make a move."
                        : "Click a star on the timeline to change that key. Drag it to change its time.");
    return;
  }
  const Key key = keys[g_key];
  Section(Format("KEY %d OF %zu", g_key + 1, keys.size()).c_str());
  {
    static float time = 0;
    static int time_of = -1;
    static bool editing = false;
    if (!editing || time_of != g_key) time = static_cast<float>(key.time), time_of = g_key;
    const Row r = Strip("time", false, false);
    const ImVec2 back = ImGui::GetCursorScreenPos();
    Label(r, "Time");
    const float to = r.b.x - kInset * g, from = to - std::max(56 * g, Width(kText * g, Format("%.2f s", time)) + 2 * g);
    Field(r, from, to);
    ImGui::InputFloat("##time", &time, 0, 0, "%.2f s");
    editing = ImGui::IsItemActive();
    // Leaving the field without a change must not round the key's time.
    if (ImGui::IsItemDeactivatedAfterEdit() && Format("%.2f", time) != Format("%.2f", key.time)) {
      const double want = time;
      if (Run(s, Format("key move %d %.6f", g_key, want))) Pick(keys, want);
    }
    EndField(r, from, to, back);
  }
  const char* const eases[] = {"Smooth", "Straight", "Ease in", "Ease out", "Ease in and out", "Hold"};
  const char* const words[] = {"smooth", "linear", "in", "out", "inout", "hold"};
  if (const int p = Stepper("Easing", eases, 6, static_cast<int>(key.ease)); p >= 0) Run(s, Format("key ease %d %s", g_key, words[p]));
  if (Action("Go to this key")) Scrub(s, key.time);
  if (Action("Replace with this view")) Run(s, Format("key update %d", g_key));
  if (Action("Delete this key", kRust) && Run(s, Format("key del %d", g_key))) g_key = -1;
}

void GameList(const Stage& s) {
  Title("GAME");
  if (Switch("Freeze", s.frozen, "On", "Off", "F6")) Run(s, Format("freeze %d", !s.frozen));
  if (Switch("Game HUD", !s.hud, "Hidden", "Shown")) Run(s, Format("hud %d", !s.hud));
  float speed = s.speed * 100;
  if (Slider("Game speed", speed, 5, 200, 100, Format("%.0f%%", speed))) Run(s, Format("speed %.3f", speed / 100));
}

// Saving and opening, for takes and for paths. Nothing is replaced or lost without a second click.
struct Shelf {
  const char *word, *folder, *title;
  char name[65];
  std::vector<std::string> names;
  std::string open;  // the one on screen
  int asked = -2;  // the row that waits for a second click, -1 for Save
  ULONGLONG asked_at = 0;
};
Shelf g_takes{"take", "takes", "TAKES", "take 1", {}}, g_paths{"path", "paths", "CAMERA PATHS", "path 1", {}};
double g_kept_length = -1;  // the take that is safe on disk
std::size_t g_kept_frames = 0;

void ShelfList(const Stage& s, const director::Status& d, Shelf& f, bool can_save) {
  ImGui::PushID(f.word);
  if (GetTickCount64() > f.asked_at + 4000) f.asked = -2;
  // A double-click is one answer, not two.
  const bool sure = GetTickCount64() > f.asked_at + 600;
  const auto ask = [&](int row) { f.asked = row, f.asked_at = GetTickCount64(); };
  const bool take = &f == &g_takes, unsaved = take && d.frames && (d.frames != g_kept_frames || d.length != g_kept_length);
  bool save = false;
  Section(f.title);
  {
    const Row r = Strip("name", false, false);
    const ImVec2 back = ImGui::GetCursorScreenPos();
    Label(r, "Name");
    const float from = r.a.x + 86 * g, size = kText * g;
    const char* const does = f.asked == -1 ? "Replace it?" : "Save";
    const float wide = Width(size, does) + 2 * 17 * g, left = r.b.x - (kInset - 17) * g - wide;
    Field(r, from, left - 14 * g);
    if (ImGui::InputText("##name", f.name, sizeof f.name)) f.asked = -2;
    EndField(r, from, left - 14 * g, back);
    ImGui::BeginDisabled(!can_save);
    ImGui::SetCursorScreenPos({left, r.a.y});
    save = ImGui::InvisibleButton("save", {wide, r.b.y - r.a.y});
    const bool over = ImGui::IsItemHovered();
    ImGui::SetCursorScreenPos(back);
    ImGui::Dummy({});
    PaintLong(r.list, art::kSwatch, {left, r.a.y + 2 * g}, {left + wide, r.b.y - 2 * g}, over ? kDeepRed : kRed);
    Write(r.list, left + wide / 2, r.middle, size, kLight, does, Align::Middle);
    ImGui::EndDisabled();
  }
  if (save) {
    const char* start = f.name + std::strspn(f.name, " \t");
    const bool there = std::any_of(f.names.begin(), f.names.end(), [&](const std::string& n) { return !_stricmp(n.c_str(), start); });
    if (there && f.asked != -1) {
      ask(-1);
    } else if (there && !sure) {
    } else if (f.asked = -2, Run(s, std::string(f.word) + " save " + start)) {
      Say(std::string("Saved ") + start + ".");
      f.open = start;
      if (take) g_kept_frames = d.frames, g_kept_length = d.length;
      g_refresh = true;
    }
  }
  for (int i = 0; i < static_cast<int>(f.names.size()); ++i) {
    ImGui::PushID(i);
    const bool asked = f.asked == i;
    const bool now = !unsaved && !_stricmp(f.names[i].c_str(), f.open.c_str());
    const Row r = Strip("open", asked || now);
    r.list->PushClipRect(r.a, {r.b.x - (asked ? 0 : 92) * g, r.b.y}, true);
    Label(r, asked ? "The take on screen is not saved. Open anyway?" : f.names[i].c_str(), asked || now ? kLight : kInk);
    r.list->PopClipRect();
    if (!asked) Write(r.list, r.b.x - kInset * g, r.middle, kText * g, now ? kLight : r.hovered ? kRed : IM_COL32(0, 34, 46, 120), now ? "Opened" : "Open", Align::Right);
    if (r.pressed) {
      if (unsaved && !asked) {
        ask(i);
      } else if (asked && !sure) {
      } else if (f.asked = -2, (!take || !d.playing || Run(s, "play 0")) && Run(s, std::string(f.word) + " load " + f.names[i])) {
        std::snprintf(f.name, sizeof f.name, "%s", f.names[i].c_str());
        f.open = f.names[i];
        g_key = -1;
        if (const director::Status opened = director::Get(); take) g_kept_frames = opened.frames, g_kept_length = opened.length;
      }
    }
    ImGui::PopID();
  }
  ImGui::PopID();
}
void FilesList(const Stage& s, const director::Status& d) {
  if (g_refresh) g_takes.names = director::Names("takes"), g_paths.names = director::Names("paths"), g_refresh = false;
  Title("FILES");
  ShelfList(s, d, g_takes, d.frames && !d.recording);
  ShelfList(s, director::Get(), g_paths, !d.path->keys().empty());
}

void List(const Stage& s, float top, float bottom) {
  const director::Status d = director::Get();
  if (g_out <= 0) return;
  const float edge = 16 * g, foot = 34 * g, width = kListWidth * g;
  const float x = kMargin * g - edge - (1 - Ease(g_out)) * (width + 80 * g);
  ImGui::SetNextWindowPos({x, top + 10 * g});
  ImGui::SetNextWindowSizeConstraints({width + 130 * g, 0}, {width + 130 * g, bottom - top - 24 * g});
  ImGui::Begin("list", nullptr, (kBare & ~ImGuiWindowFlags_NoResize) | ImGuiWindowFlags_AlwaysAutoResize | (s.flying ? ImGuiWindowFlags_NoInputs : 0));
  ImDrawList* list = ImGui::GetWindowDrawList();
  const ImVec2 at = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
  // Twice, because the picture itself lets a lot through.
  for (int i = 0; i < 2; ++i) Paint(list, art::kPanel, {at.x, at.y + 44 * g}, {at.x + width + 2 * edge, at.y + size.y}, IM_COL32(158, 180, 224, 236));
  ImGui::SetCursorPos({edge, ImGui::GetCursorPosY()});
  ImGui::BeginGroup();
  ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
  // The rows end where the panel does; the room to the right of it is for the title's torn end.
  ImGui::PushClipRect(at, {at.x + size.x, at.y + size.y}, false);
  ImGui::BeginChild("rows", {width, 0}, ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysAutoResize, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | (s.flying ? ImGuiWindowFlags_NoInputs : 0));
  ImGui::PushClipRect({at.x - 40 * g, at.y}, {at.x + size.x, at.y + size.y}, false);
  if (g_tab == kCameraTab) CameraList(s, d);
  if (g_tab == kPathTab) PathList(s, d);
  if (g_tab == kGameTab) GameList(s);
  if (g_tab == kFilesTab) FilesList(s, d);
  ImGui::PopClipRect();
  ImGui::EndChild();
  ImGui::PopClipRect();
  ImGui::PopItemFlag();
  ImGui::EndGroup();
  ImGui::Dummy({width + 130 * g - edge, foot});
  if (ImGui::GetScrollY() + 1 < ImGui::GetScrollMaxY()) {
    const ImVec2 c{at.x + edge + width / 2, at.y + size.y - 14 * g};
    ImGui::GetForegroundDrawList()->AddTriangleFilled({c.x - 10 * g, c.y - 6 * g}, {c.x + 10 * g, c.y - 6 * g}, {c.x, c.y + 6 * g}, kRed);
  }
  ImGui::End();
}

// ---- the strip with the tabs, as on the main menu
float Tabs(const Stage& s, const director::Status& d) {
  const float line = std::round(4 * g), height = std::round(50 * g), top = std::round(30 * g - (1 - Ease(g_up)) * 110 * g), room = std::round(30 * g);
  const float wide = Screen().x, middle = top + line + height / 2, size = 30 * g;
  ImDrawList* list = Begin("tabs", {0, top - room}, {wide, height + 2 * line + 2 * room}, !s.flying);
  list->AddRectFilled({0, top}, {wide, top + line}, kRed);
  list->AddRectFilled({0, top + line}, {wide, top + line + height}, kNight);
  list->AddRectFilled({0, top + line + height}, {wide, top + 2 * line + height}, kRed);
  const char* const names[kTabs] = {"CAMERA", "PATH", "GAME", "FILES"};
  constexpr float pad = 31;
  float x = (kMargin + kInset - pad) * g;
  for (int i = 0; i < kTabs; ++i) {
    const float w = Width(size, names[i], 1.5f * g) + 2 * pad * g;
    ImGui::SetCursorScreenPos({x, top + line});
    if (ImGui::InvisibleButton(names[i], {w, height})) g_tab = i, g_refresh = true;
    const bool over = ImGui::IsItemHovered(), chosen = i == g_tab && !s.flying;
    if (chosen) {
      Paint(list, art::kScribble, {x + w / 2 - 82 * g, middle - 52 * g}, {x + w / 2 + 82 * g, middle + 50 * g}, IM_COL32(214, 222, 240, 120));
      PaintLong(list, art::kSwatch, {x, top}, {x + w, top + 2 * line + height}, kRed);
    }
    Write(list, x + w / 2, middle, chosen ? 34 * g : size, chosen || over ? kLight : s.flying ? IM_COL32(140, 186, 240, 190) : kSkyBlue, names[i], Align::Middle, 1.5f * g);
    x += w + 4 * g;
  }
  if (s.flying) Keys(list, x + 12 * g, middle, 20 * g, "TAB");
  // What the picture is, at the other end.
  const char* const views[] = {"GAME CAMERA", "FREE CAMERA", "CAMERA PATH"};
  std::string text = std::string(views[View(d)]) + Format("  %.0f\xC2\xB0", camera::Current().fov);
  if (s.frozen) text += "  FROZEN";
  float right = wide - (kMargin - 28) * g;
  {
    const float w = Width(size, text, 1.5f * g) + 56 * g;
    if (s.flying) {
      PaintLong(list, art::kSwatch, {right - w, top}, {right, top + 2 * line + height}, kRed);
    }
    Write(list, right - 28 * g, middle, size, s.flying ? kLight : kSkyBlue, text, Align::Right, 1.5f * g);
    right -= w;
  }
  if (d.recording) {
    const std::string clock = "REC " + Clock(d.clock);
    const float w = Width(size, clock) + 44 * g;
    right -= 10 * g + w;
    PaintLong(list, art::kSwatch, {right, top}, {right + w, top + 2 * line + height}, kRed);
    Write(list, right + 22 * g, middle, size, kLight, clock);
  }
  ImGui::End();
  return top + 2 * line + height;
}

// ---- the band along the bottom: the same red as the title screen, with the take on it
struct Tool {
  bool pressed;
  float end;
};
enum class Lamp { Off, On, Under };  // Under: a line below, for what stays on by itself
Tool Button(ImDrawList* list, float x, float middle, float height, const char* key, const char* name, Lamp lamp = Lamp::Off) {
  const bool lit = lamp == Lamp::On;
  const std::string_view text(name, ImGui::FindRenderedTextEnd(name) - name);
  const float size = 25 * g, pad = 18 * g, keys = key ? Keys(list, 0, 0, 18 * g, key, true) + 9 * g : 0, words = Width(size, text, g);
  const float w = keys + words + 2 * pad;
  ImGui::SetCursorScreenPos({x, middle - height / 2});
  const bool pressed = ImGui::InvisibleButton(name, {w, height}), over = ImGui::IsItemHovered();
  if (lit) PaintLong(list, art::kSwatch, {x, middle - height / 2 + g}, {x + w, middle + height / 2 - g}, kRed);
  if (lamp == Lamp::Under) list->AddRectFilled({x + pad, middle + 15 * g}, {x + w - pad, middle + 18 * g}, ImGui::GetColorU32(kLight));
  if (key) Keys(list, x + pad, middle, 18 * g, key);
  Write(list, x + pad + keys, middle, size, lamp != Lamp::Off || over ? kLight : kSkyBlue, text, Align::Left, g);
  return {pressed, x + w};
}

// Numbers that do not wobble as they run.
void Digits(ImDrawList* list, float x, float y, float size, ImU32 colour, const std::string& text) {
  const float wide = Width(size, "0");
  for (const char& c : text) {
    const float w = c >= '0' && c <= '9' ? wide : Width(size, {&c, 1});
    Write(list, x + w / 2, y, size, colour, {&c, 1}, Align::Middle);
    x += w;
  }
}

void Transport(const Stage& s, const director::Status& d, ImDrawList* list, float top, float height) {
  const float middle = top + height / 2, wide = Screen().x;
  // A narrow window gets smaller buttons rather than buttons on top of each other.
  static float need = 0;
  const float whole = g;
  g *= std::min(1.f, wide / std::max(need, 1.f));
  constexpr float pad = 18;  // of a button
  float x = (kMargin - pad) * g;
  const auto button = [&](const char* key, const char* name, Lamp lamp = Lamp::Off) {
    const Tool t = Button(list, x, middle, height, key, name, lamp);
    x = t.end;
    return t.pressed;
  };
  if (button("F11", d.recording ? "STOP##record" : "RECORD##record", d.recording ? Lamp::On : Lamp::Off)) Run(s, Format("rec %d", !d.recording));
  ImGui::BeginDisabled(!d.frames || d.recording);
  if (button("F12", d.playing ? "STOP##play" : "PLAY##play", d.playing ? Lamp::On : Lamp::Off)) Run(s, Format("play %d", !d.playing));
  ImGui::BeginDisabled(!d.playing);
  if (button("SPACE", d.paused ? "RESUME" : "PAUSE")) Run(s, Format("pause %d", !d.paused));
  ImGui::EndDisabled();
  if (button(nullptr, "LOOP", d.loop ? Lamp::Under : Lamp::Off)) Run(s, Format("loop %d", !d.loop));
  x += 8 * g;
  {
    // Playback speed: drag sideways, double-click for normal.
    ImGui::SetCursorScreenPos({x, top});
    const float w = 306 * g, words = Width(25 * g, "TAKE SPEED", g) + 12 * g;
    ImGui::InvisibleButton("rate", {w, height});
    const bool over = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    const float from = x + 18 * g + words, to = x + w - 68 * g, reach = to - from;
    if (over && ImGui::IsMouseDoubleClicked(0)) Run(s, "rate 1");
    else if (held && ImGui::GetIO().MouseClickedLastCount[0] < 2 && (ImGui::IsItemActivated() || ImGui::GetIO().MouseDelta.x != 0)) {
      float v = std::clamp((ImGui::GetIO().MousePos.x - from) / reach, 0.f, 1.f) * 2;
      if (std::fabs(v - 1) < 0.06f) v = 1;
      Run(s, Format("rate %.3f", std::max(v, 0.05f)));
    }
    const float at = from + std::clamp(d.rate / 2, 0.f, 1.f) * reach;
    Write(list, x + 18 * g, middle, 25 * g, over || held ? kLight : kSkyBlue, "TAKE SPEED", Align::Left, g);
    list->AddRectFilled({from, middle - 2 * g}, {to, middle + 2 * g}, ImGui::GetColorU32(IM_COL32(140, 186, 240, 90)));
    list->AddRectFilled({from, middle - 2 * g}, {at, middle + 2 * g}, ImGui::GetColorU32(kSkyBlue));
    list->AddRectFilled({at - 3 * g, middle - 10 * g}, {at + 3 * g, middle + 10 * g}, ImGui::GetColorU32(over || held ? IM_COL32_WHITE : kLight));
    Write(list, to + 14 * g, middle, 25 * g, over || held ? kLight : kSkyBlue, Format("%.2fx", d.rate));
    x += w;
  }
  ImGui::EndDisabled();

  // Where we are in the take, in the middle of the screen when there is room.
  const std::string now = Clock(d.playing || d.recording ? d.clock : 0), all = d.recording ? "" : " / " + Clock(d.length);
  const float size = 34 * g, w = Width(size, "0") * 5 + Width(size, ":."), total = w + Width(25 * g, all) + 8 * g;
  const float clock = std::max(x + 16 * g, (wide - total) / 2);
  const float clock_end = std::max(x + 16 * g, 0.f) + total;
  Digits(list, clock, middle, size, kLight, now);
  Digits(list, clock + w + 8 * g, middle + 1.5f * g, 25 * g, kSkyBlue, all);

  const char* const names[] = {"ADD KEY", "UNDO", "REDO"};
  const char* const keys[] = {"K", "CTRL Z", "CTRL Y"};
  float right = wide - (kMargin - pad) * g;
  for (int i = 2; i >= 0; --i) {
    right -= Keys(list, 0, 0, 18 * g, keys[i], true) + Width(25 * g, names[i], g) + 45 * g;
    ImGui::BeginDisabled(!d.frames || d.recording);
    if (Button(list, right, middle, height, keys[i], names[i]).pressed) i == 0 ? AddKey(s) : static_cast<void>(Run(s, i == 1 ? "path undo" : "path redo"));
    ImGui::EndDisabled();
  }
  need = (clock_end + 12 * g + wide - right) * whole / g;
  g = whole;
}

void Timeline(const Stage& s, const director::Status& d, ImDrawList* list, ImVec2 a, ImVec2 b) {
  const float left = a.x, width = b.x - a.x, lane = std::round(a.y + 66 * g), half = std::round(16 * g), ruler = a.y + 24 * g;
  const double length = std::max(d.length, 0.001);
  const auto x = [&](double t) { return left + static_cast<float>(std::clamp(t / length, 0.0, 1.0)) * width; };
  PaintLong(list, art::kStroke, {left - 26 * g, lane - half - 3 * g}, {b.x + 26 * g, lane + half + 3 * g}, IM_COL32(70, 14, 22, 255), 0.06f, 0.06f);
  if (!d.frames || d.recording) {
    g_dragging = -1;
    g_scrubbing = false;
    Write(list, (a.x + b.x) / 2, lane, 26 * g, kLight, d.recording ? "RECORDING" : "Record a line, or open a saved take under FILES", Align::Middle);
    return;
  }
  ImGui::SetCursorScreenPos({a.x - 14 * g, a.y});
  ImGui::InvisibleButton("timeline", {width + 28 * g, b.y - a.y});
  const bool hovered = ImGui::IsItemHovered();
  const ImVec2 mouse = ImGui::GetIO().MousePos;

  // Marks no closer than 90 pixels.
  double step = 0.1;
  for (const double candidate : {0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0}) {
    step = candidate;
    if (step / length * width >= 90 * g) break;
  }
  for (double t = 0; t <= length + 1e-6; t += step) {
    list->AddRectFilled({std::round(x(t)), ruler - 9 * g}, {std::round(x(t)) + std::round(2 * g), ruler + 12 * g}, IM_COL32(222, 200, 198, 130));
    const std::string text = step < 1 ? Format("%.1f", t) : Format("%d:%02d", static_cast<int>(t + 0.5) / 60, static_cast<int>(t + 0.5) % 60);
    if (x(t) + 44 * g < b.x) Write(list, x(t) + 8 * g, ruler - g, 19 * g, IM_COL32(236, 208, 204, 255), text);
  }
  const float head = std::round(x(d.clock));
  if (d.playing) {
    list->PushClipRect({left - 30 * g, a.y}, {head, b.y}, true);
    PaintLong(list, art::kStroke, {left - 26 * g, lane - half - 3 * g}, {b.x + 26 * g, lane + half + 3 * g}, IM_COL32(196, 178, 176, 255), 0.06f, 0.06f);
    list->PopClipRect();
  }

  const auto& keys = d.path->keys();
  const int count = static_cast<int>(keys.size());
  const float r = 15 * g;
  int near_key = -1;
  for (int i = 0; i < count; ++i)
    if (hovered && std::fabs(mouse.x - x(keys[i].time)) < r && std::fabs(mouse.y - lane) < r + 5 * g) near_key = i;
  const double under = std::clamp(static_cast<double>((mouse.x - left) / width), 0.0, 1.0) * length;
  const bool started = ImGui::IsItemActivated();
  if (started) {
    if (near_key >= 0) Pick(keys, keys[near_key].time), g_dragging = near_key, g_drag_time = keys[near_key].time, g_tab = kPathTab;
    else g_scrubbing = true;
  }
  if (ImGui::IsItemActive()) {
    if (g_dragging >= 0 && ImGui::IsMouseDragging(0, 3 * g)) g_drag_time = under;
    if (g_scrubbing && (started || std::fabs(under - d.clock) > 1e-4)) Scrub(s, under);
  } else {
    if (g_dragging >= 0 && g_dragging < count && std::fabs(g_drag_time - keys[g_dragging].time) > 1e-6 && Run(s, Format("key move %d %.6f", g_dragging, g_drag_time)))
      Pick(keys, g_drag_time);
    g_dragging = -1;
    g_scrubbing = false;
  }
  if (near_key >= 0 || g_dragging >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

  if (d.playing) {
    list->AddRectFilled({head - 2 * g, a.y + 8 * g}, {head + 2 * g, b.y - 8 * g}, IM_COL32_WHITE);
    list->AddTriangleFilled({head - 9 * g, a.y + 6 * g}, {head + 9 * g, a.y + 6 * g}, {head, a.y + 19 * g}, IM_COL32_WHITE);
  }
  // Each key is a star.
  for (int i = 0; i < count; ++i) {
    const bool chosen = i == g_key;
    const float size = (chosen ? 20 : i == near_key ? 18 : 15) * g;
    const ImVec2 c{x(i == g_dragging ? g_drag_time : keys[i].time), lane};
    Paint(list, art::kStar, {c.x - size - 3 * g, c.y - size - 3 * g}, {c.x + size + 3 * g, c.y + size + 3 * g}, IM_COL32(40, 8, 14, 255));
    Paint(list, art::kStar, {c.x - size, c.y - size}, {c.x + size, c.y + size}, chosen ? IM_COL32(255, 204, 92, 255) : IM_COL32_WHITE);
  }
}

float Bottom(const Stage& s) {
  const director::Status d = director::Get();
  const ImVec2 screen = Screen();
  const float line = std::round(4 * g), strip = std::round(50 * g), band = std::round(104 * g), foot = std::round(52 * g), gap = std::round(5 * g);
  const float whole = line + strip + band + gap + line + gap + foot;
  const float top = std::round(screen.y - whole + (1 - Ease(g_up)) * whole);
  ImDrawList* list = Begin("bottom", {0, top}, {screen.x, whole}, !s.flying);
  float y = top;
  list->AddRectFilled({0, y}, {screen.x, y + line}, kRed);
  y += line;
  list->AddRectFilled({0, y}, {screen.x, y + strip}, kNight | IM_COL32_A_MASK);
  Transport(s, d, list, y, strip);
  y += strip;
  list->AddRectFilled({0, y}, {screen.x, y + band}, kRed);
  // The name, set like the one on the title screen.
  const float big = 80 * g, little = 24 * g, name = Width(big, "DOLLY"), right = screen.x - kMargin * g;
  Write(list, right - name, y + 41 * g, big, kLight, "DOLLY");
  Write(list, right - name, y + 86 * g, little, kLight, "PROJECT 8", Align::Left, (name - Width(little, "PROJECT 8")) / 8);
  Timeline(s, d, list, {kMargin * g, y}, {right - name - 86 * g, y + band});
  y += band;
  list->AddRectFilled({0, y}, {screen.x, y + gap}, kNight);
  y += gap;
  list->AddRectFilled({0, y}, {screen.x, y + line}, kRed);
  y += line;
  list->AddRectFilled({0, y}, {screen.x, y + gap}, kNight);
  y += gap;
  list->AddRectFilled({0, y}, {screen.x, screen.y}, IM_COL32(0, 0, 0, 255));

  struct Prompt {
    const char *keys, *does;
  };
  constexpr Prompt fly[] = {{"TAB", "MENU"}, {"MOUSE", "LOOK"}, {"W A S D", "MOVE"}, {"E/Q", "UP/DOWN"}, {"WHEEL", "ZOOM"}, {"Z/C", "ROLL"}, {"SHIFT", "FAST"}, {"CTRL", "SLOW"}, {"F2", "HIDE ALL"}, {"F8", "CLOSE"}};
  constexpr Prompt point[] = {{"TAB", "FLY"}, {"RIGHT_MOUSE", "LOOK"}, {"</>", "STEP"}, {"F6", "FREEZE"}, {"F2", "HIDE ALL"}, {"F8", "CLOSE"}};
  const Prompt* const prompts = s.flying ? fly : point;
  const int count = s.flying ? static_cast<int>(std::size(fly)) : static_cast<int>(std::size(point));
  float size = 25 * g, space = 34 * g, total = 0;
  const auto measure = [&] {
    total = -space;
    for (int i = 0; i < count; ++i) total += Keys(list, 0, 0, size * 0.8f, prompts[i].keys, true) + 9 * g + Width(size, prompts[i].does) + space;
  };
  measure();
  if (total > screen.x - 60 * g) {
    const float fit = (screen.x - 60 * g) / total;
    size *= fit, space *= fit;
    measure();
  }
  float x = (screen.x - total) / 2;
  const float middle = (y + screen.y) / 2;
  for (int i = 0; i < count; ++i) {
    x += Keys(list, x, middle, size * 0.8f, prompts[i].keys) + 9 * g;
    x += Write(list, x, middle, size, kGrey, prompts[i].does) + space;
  }
  ImGui::End();
  return top;
}

// The last message, like the game's "PRESS START TO SKIP", and the running recording while the menu is closed.
void Signs(const Stage& s, float bottom) {
  const director::Status d = director::Get();
  const bool said = GetTickCount64() < g_said_until;
  if (!said && (!d.recording || s.open || s.clean)) return;
  ImDrawList* list = ImGui::GetForegroundDrawList();
  const float size = 28 * g;
  // Words, with what stands in brackets drawn as keys.
  const auto line = [&](float x, float y, const std::string& text, bool measure) {
    const float start = x;
    for (std::size_t i = 0; i < text.size();) {
      const bool key = text[i] == '[';
      const std::size_t end = std::min(text.find(key ? ']' : '[', i), text.size());
      const std::string part = text.substr(i + key, end - i - key);
      if (key) x += Keys(list, x, y, size * 0.8f, part, measure);
      else x += measure ? Width(size, part) : Write(list, x, y, size, kLight, part);
      i = end + key;
    }
    return x - start;
  };
  if (said) {
    const float w = line(0, 0, g_said, true), y = bottom - 46 * g, x = (Screen().x - w) / 2;
    PaintLong(list, art::kBlack, {x - 44 * g, y - 25 * g}, {x + w + 44 * g, y + 25 * g}, IM_COL32(255, 255, 255, 225));
    line(x, y, g_said, false);
  }
  if (d.recording && !s.open && !s.clean) {
    const std::string text = "REC " + Clock(d.clock);
    const float x = (kMargin - 22) * g, y = 60 * g, w = Width(size, "REC 0:00.00") + 44 * g;
    PaintLong(list, art::kSwatch, {x, y - 25 * g}, {x + w, y + 25 * g}, kRed);
    Digits(list, x + 22 * g, y, size, kLight, text);
    line(x + w + 12 * g, y, "[F11]", false);
  }
}
}  // namespace

void Say(const std::string& text) {
  g_said = text;
  g_said_until = GetTickCount64() + 5000;
}

bool Run(const Stage& s, const std::string& command) {
  const std::string reply = s.run(command);
  const bool ok = reply.rfind("error: ", 0) != 0;
  if (!ok) {
    std::string why = reply.substr(7);
    if (!why.empty()) why[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(why[0])));
    if (!why.empty() && std::isalnum(static_cast<unsigned char>(why.back()))) why += '.';
    Say(why);
  }
  return ok;
}

bool HasSigns() {
  const director::Status d = director::Get();
  if (d.note != g_last_note) {
    g_last_note = d.note;
    if (!d.note.empty()) Say(d.note);
  }
  return d.recording || GetTickCount64() < g_said_until;
}

void Scrub(const Stage& stage, double seconds) {
  const director::Status d = director::Get();
  if (d.recording) return Say("Stop recording first. [F11]");
  if (!d.frames) return Say("Record a line first. [F11]");
  if (!d.playing && (!Run(stage, "play 1") || !Run(stage, "pause 1"))) return;
  if (!d.paused && d.playing) Run(stage, "pause 1");
  Run(stage, Format("seek %.6f", std::max(seconds, 0.0)));
}

void AddKey(const Stage& stage) {
  const director::Status before = director::Get();
  if (!before.frames) return Say("Record a line first. [F11]");
  if (!before.playing) return Say("Click the timeline first. A key goes where the playhead is.");
  if (!Run(stage, "key set")) return;
  const director::Status d = director::Get();
  Pick(d.path->keys(), d.clock, 0.011);
  Say(Format("Key %d of %zu is set.", g_key + 1, d.path->keys().size()));
}

void Closed() {
  g_fresh = true;
  g_said_until = 0;
}

void Draw(const Stage& stage, float scale) {
  g = scale;
  if (g_fresh) {
    ImGui::ClearActiveID();
    g_dragging = -1;
    g_scrubbing = g_fresh = false;
    g_up = g_out = 0;
  }
  // Undo and redo can take the chosen key away or give its place to another.
  if (const auto& keys = director::Get().path->keys(); g_key >= 0 && (g_key >= static_cast<int>(keys.size()) || std::fabs(keys[g_key].time - g_key_time) > 1e-6)) Pick(keys, g_key_time);
  const float step = ImGui::GetIO().DeltaTime / 0.22f;
  g_up = stage.open ? std::min(1.f, g_up + step) : 0;
  g_out = stage.open ? std::clamp(g_out + (stage.flying ? -step : step), 0.f, 1.f) : 0;
  if (stage.flying || stage.looking) ImGui::SetWindowFocus(nullptr);  // a name being typed must not hold on to the keys
  float bottom = Screen().y - 60 * g;
  if (stage.open) {
    const float top = Tabs(stage, director::Get()), whole = 224 * g;
    List(stage, top, Screen().y - whole);  // before the band, so a typed time belongs to the key it was typed for
    bottom = Bottom(stage);
  }
  Signs(stage, bottom);
}
}  // namespace dolly::ui
