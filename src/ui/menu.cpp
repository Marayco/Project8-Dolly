#include "ui/menu.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>
#include <vector>

#include "core/roster.h"
#include "core/span.h"
#include "core/stock.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "plugin/camera.h"
#include "plugin/director.h"
#include "plugin/effects.h"
#include "plugin/exporter.h"
#include "plugin/looks.h"
#include "plugin/quality.h"
#include "ui/keys.h"
#include "ui/rows.h"
#include "ui/style.h"

namespace dolly::ui {
namespace {
std::string g_said, g_last_note, g_last_export;
ULONGLONG g_said_until = 0;
int g_key = -1;         // the chosen key
double g_key_time = 0;  // and its time, which finds it again when the order changes
int g_dragging = -1;
double g_drag_time = 0, g_drag_from = 0;  // where it is now, and where it was taken hold of
Span g_span, g_span_now;  // the part of the take on the timeline: where it is going, and where it is on the way there
std::size_t g_span_frames = 0;
double g_span_length = -1;  // of the take it belongs to
enum Tab { kCameraTab, kPathTab, kLookTab, kWorldTab, kQualityTab, kFilesTab, kExportTab, kSettingsTab, kTabs };
int g_tab = kCameraTab;
bool g_scrubbing = false, g_fresh = true;
bool g_on_timeline = false;  // the pointer is
bool g_refresh = true;  // the lists of saved files
std::vector<std::string> g_luts;
bool g_name_it = false;  // the name of the take is about to be typed
bool g_fly_after = false;  // the search was opened while flying
std::string g_kept_name;  // the recording that was just saved, for its sign
double g_kept_seconds = 0;
ULONGLONG g_kept_since = 0, g_kept_until = 0;
float g_up = 0;         // the bars have come in, 0 to 1
float g_out = 0;        // the list has come in, 0 to 1

std::string Clock(double t) { return Format("%d:%05.2f", static_cast<int>(t) / 60, std::fmod(t, 60.0)); }
float Ease(float t) { return 1 - (1 - t) * (1 - t) * (1 - t); }
void Pick(const std::vector<Key>& keys, double time, double within = 1e-4) {
  g_key = -1;
  for (int i = 0; i < static_cast<int>(keys.size()); ++i)
    if (std::fabs(keys[i].time - time) < within) g_key = i, g_key_time = keys[i].time;
}
// A slider whose change counts when it is let go, so a drag is one step to undo.
int g_opened = 0;  // how many times the menu came up
struct Drag {
  float value = 0;
  bool held = false;
  int since = 0;
  void Follow(float now) {
    if (since != g_opened) held = false, since = g_opened;  // the menu closed under it
    if (!held) value = now;
  }
  bool Done(float now) {
    const bool changed = std::fabs(value - now) > 1e-4f;
    held = changed && ImGui::IsMouseDown(0);
    return changed && !held;
  }
};
// Even steps of a factor: as much room from 1 to 2 metres as from 50 to 100.
bool LogSlider(const char* label, float& value, float low, float high, float usual, const std::string& shown) {
  float at = std::log(std::clamp(value, low, high) / low);
  if (!Slider(label, at, 0, std::log(high / low), std::log(usual / low), shown)) return false;
  value = low * std::exp(at);
  return true;
}
std::string Metres(float v) { return Format(v < 10 ? "%.2f m" : v < 100 ? "%.1f m" : "%.0f m", v); }
ImVec2 Screen() { return ImGui::GetIO().DisplaySize; }

constexpr ImGuiWindowFlags kBare = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoFocusOnAppearing;
ImDrawList* Begin(const char* name, ImVec2 at, ImVec2 size, bool usable) {
  ImGui::SetNextWindowPos(at);
  ImGui::SetNextWindowSize(size);
  ImGui::Begin(name, nullptr, kBare | (usable ? 0 : ImGuiWindowFlags_NoInputs));
  return ImGui::GetWindowDrawList();
}

// ---- what each tab holds
int View(const director::Status& d) { return camera::Free() ? 1 : d.playing && d.use_path && !d.path->keys().empty() ? 2 : 0; }

void Scrub(const Stage& stage, double seconds) {
  const director::Status d = director::Get();
  if (d.recording) return Say("Stop recording first. [@record]");
  if (!d.frames) return Say("Record a line first. [@record]");
  if (!d.playing && (!Run(stage, "play 1") || !Run(stage, "pause 1"))) return;
  if (!d.paused && d.playing) Run(stage, "pause 1");
  Run(stage, Format("seek %.6f", std::max(seconds, 0.0)));
}

// A key goes where the playhead is.
void AddKey(const Stage& stage) {
  const director::Status before = director::Get();
  if (!before.frames || before.recording) return Say(before.recording ? "Stop recording first. [@record]" : "Record a line first. [@record]");
  if (!before.playing) Scrub(stage, 0);
  if (!Run(stage, "key set")) return;
  const director::Status d = director::Get();
  Pick(d.path->keys(), d.clock, 0.011);
  Say(Format("Key %d of %zu is set, at ", g_key + 1, d.path->keys().size()) + Clock(d.clock) + ".");
}
void RemoveKey(const Stage& s, int index) {
  if (!Run(s, Format("key del %d", index))) return;
  g_key = -1;
  Say(Format("Removed. Keys left: %zu.", director::Get().path->keys().size()));
}
int KeyAt(const director::Status& d) {
  for (int i = 0; d.playing && i < static_cast<int>(d.path->keys().size()); ++i)
    if (std::fabs(d.path->keys()[i].time - d.clock) < 0.011) return i;
  return -1;
}
void JumpToKey(const Stage& s, bool on) {
  const director::Status d = director::Get();
  const auto& keys = d.path->keys();
  if (!d.frames || keys.empty()) return Say(d.frames ? "There are no keys yet. [@key] adds one." : "Record a line first. [@record]");
  const double now = d.playing ? d.clock : on ? -1 : 0;
  int found = -1;
  for (int i = 0; i < static_cast<int>(keys.size()); ++i)
    if (on ? keys[i].time > now + 1e-3 && found < 0 : keys[i].time < now - 1e-3) found = i;
  if (found < 0) return Say(on ? "This is after the last key." : "This is before the first key.");
  Scrub(s, keys[found].time);
  Pick(keys, keys[found].time);
}
void LookThroughPath(const Stage& s) {
  const director::Status d = director::Get();
  if (d.path->keys().empty()) return Say("There is no camera path yet. [@key] adds a key.");
  if (d.recording) return Say("Stop recording first. [@record]");
  if (!d.playing) Scrub(s, d.path->keys().front().time);
  if (director::Get().playing && Run(s, "usepath 1")) Run(s, "view path");
}

void CameraList(const Stage& s, const director::Status& d) {
  Title("CAMERA");
  const char* const views[] = {"Game", "Free", "Path"};
  const int picked = Choice("View", views, 3, View(d));
  if (picked == 0) Run(s, "view path"), Run(s, "usepath 0");
  if (picked == 1) Run(s, "view own");
  if (picked == 2) LookThroughPath(s);
  camera::Shot shot = camera::Current();
  ImGui::BeginDisabled(!camera::Free());
  bool moved = Slider("Field of view", shot.fov, 5, 140, 60, Format("%.0f\xC2\xB0", shot.fov));
  float roll = std::remainder(shot.angles.roll, 2 * kPi) * 180 / kPi;
  if (std::fabs(roll) < 0.05f) roll = 0;
  if (Slider("Roll", roll, -90, 90, 0, Format("%.1f\xC2\xB0", roll))) shot.angles.roll = roll * kPi / 180, moved = true;
  if (moved) camera::Place(shot);
  ImGui::EndDisabled();
  float speed = std::sqrt(s.fly_speed);  // finer at the slow end
  if (Slider("Flying speed", speed, std::sqrt(0.1f), 10, std::sqrt(6.f), Format("%.1f m/s", s.fly_speed))) Run(s, Format("flyspeed %.3f", speed * speed));
}

void PathList(const Stage& s, const director::Status& d) {
  Title("CAMERA PATH");
  const Rules& rules = d.path->rules();
  const char* const aims[] = {"As filmed", "At the skater"};
  if (const int p = Choice("Aim", aims, 2, rules.aim == Aim::LookAt); p >= 0) Run(s, p ? "path aim lookat" : "path aim free");
  if (rules.aim == Aim::LookAt) {
    static Drag height;
    height.Follow(rules.look_offset.y);
    Slider("Look height", height.value, -1, 3, 1, Format("%.2f m", height.value));
    if (height.Done(rules.look_offset.y)) Run(s, Format("path look %.3f %.3f %.3f", rules.look_offset.x, height.value, rules.look_offset.z));
  }
  const char* const frames[] = {"The world", "The skater"};
  if (const int p = Choice("Moves with", frames, 2, rules.frame == Frame::Follow); p >= 0) Run(s, p ? "path frame follow" : "path frame world");

  const auto& keys = d.path->keys();
  if (g_key < 0) {
    Section(keys.empty() ? "NO KEYS YET" : Format("%zu KEYS", keys.size()).c_str());
    const std::string how = "ick a moment on the timeline, fly to your shot and press " + Word("key") + ".";
    Hint((!d.frames       ? "Record a line with " + Word("record") + " first. Then film it: p" + how
          : keys.empty() ? "P" + how + " Two keys make a move."
                         : std::string("Click a star on the timeline to change that key. Drag it to change its time. The mouse wheel zooms into the timeline.")).c_str());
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
  if (looks::Get().focus) {
    const char* const whose[] = {"As the look", "Its own"};
    if (const int p = Choice("Focus", whose, 2, key.focus > 0); p >= 0 && p != (key.focus > 0)) Run(s, Format("key focus %d %.3f", g_key, p ? looks::FocusNow() : 0.f));
    if (key.focus > 0) {
      static Drag focus;
      static int focus_of = -1;
      if (focus_of != g_key) focus.held = false, focus_of = g_key;
      focus.Follow(key.focus);
      LogSlider("Focus distance", focus.value, 0.3f, 200, key.focus, Metres(focus.value));
      if (focus.Done(key.focus)) Run(s, Format("key focus %d %.3f", g_key, focus.value));
    }
  }
  if (Action("Go to this key")) Scrub(s, key.time);
  if (Action("Fly on from this key") && (Scrub(s, key.time), director::Get().playing) && Run(s, "free 1")) Run(s, Format("key view %d", g_key));
  if (Action("Replace with this view")) Run(s, Format("key update %d", g_key));
  if (Action("Delete this key", kRust) && Run(s, Format("key del %d", g_key))) g_key = -1;
}

void NeedsDepth(const char* what) {
  static ULONGLONG since = 0, drawn = 0;
  const ULONGLONG now = GetTickCount64();
  if (effects::DepthSeen() || now > drawn + 500) since = now;  // it takes a moment to arrive
  drawn = now;
  if (now > since + 1500) Hint(Format("%s the game's depth, which has not arrived. Load a level, or restart the game.", what).c_str());
}
template <class Set>
void FocusRows(const Stage& s, const Look& look, const Set& set) {
  const char* const sharp[] = {"Everything", "Skater", "Distance"};
  if (const int p = Choice("Sharp", sharp, 3, !look.focus ? 0 : look.on_skater ? 1 : 2); p >= 0) {
    Run(s, p ? "look focus 1" : "look focus 0");
    // Starts from what is sharp now.
    if (p == 2 && look.focus && look.on_skater) set("distance", looks::FocusNow());
    if (p) Run(s, p == 1 ? "look skater 1" : "look skater 0");
  }
  if (look.focus) {
    const auto share = [&](const char* label, const char* name, float v, float high, float usual) {
      if (Slider(label, v, 0, high, usual, Format("%.0f%%", v * 100))) set(name, std::fabs(v - usual) < 0.02f * high ? usual : v);
    };
    if (float v = look.distance; !look.on_skater && LogSlider("Distance", v, 0.3f, 200, 5, Metres(v))) set("distance", v);
    if (float v = look.aperture; LogSlider("Aperture", v, 0.2f, 22, 1.4f, Format(v < 10 ? "f/%.1f" : "f/%.0f", v))) set("aperture", v);
    // Finer near nothing, where a hand's width matters.
    if (float v = std::sqrt(look.zone); Slider("Sharp zone", v, 0, std::sqrt(20.f), 0, look.zone > 0 ? "\xC2\xB1 " + Metres(look.zone) : "Off")) set("focus.zone", v < 0.1f ? 0 : v * v);
    share("Near blur", "focus.front", look.front, 2, 1);
    share("Far blur", "focus.back", look.back, 2, 1);
    const char* const shapes[] = {"Round", "Six blades", "Tall", "Ring"};
    if (const int p = Stepper("Blur shape", shapes, 4, std::clamp(static_cast<int>(look.shape + 0.5f), 0, 3)); p >= 0) set("focus.shape", static_cast<float>(p));
    share("Bright spots", "focus.lights", look.lights, 1, 0);
    NeedsDepth("Focus needs");
  }
}
template <class Set, class Amount>
void ColourRows(const Stage&, const Look& look, const Set& set, const Amount& amount) {
  if (float v = look.exposure; Slider("Exposure", v, -4, 4, 0, Format(std::fabs(v) < 0.005f ? "0" : "%+.2f", v))) set("exposure", std::fabs(v) < 0.06f ? 0 : v);
  amount("Contrast", "contrast", look.contrast);
  amount("Saturation", "saturation", look.saturation);
  amount("Vibrance", "vibrance", look.vibrance);
  amount("Clarity", "clarity", look.clarity);
  amount("Temperature", "temperature", look.temperature);
  amount("Tint", "tint", look.tint);
  amount("Cold shadows, warm lights", "split", look.split);
  static int part = 0;
  const char* const parts[] = {"All", "Red", "Green", "Blue"};
  const char* const suffix[] = {"all", "red", "green", "blue"};
  if (const int p = Choice("Balance", parts, 4, part); p >= 0) part = p;
  const int at = (part + 3) % 4;
  amount("Shadows", Format("lift.%s", suffix[part]).c_str(), look.lift[at]);
  amount("Middle", Format("gamma.%s", suffix[part]).c_str(), look.gamma[at]);
  amount("Highlights", Format("gain.%s", suffix[part]).c_str(), look.gain[at]);
}
template <class Set, class Amount>
void FilmRows(const Stage& s, const Look& look, const Set& set, const Amount& amount) {
  // Dolly's own stocks, and after them the tables somebody put into its folder.
  std::vector<const char*> names{"None"};
  for (const char* n : StockNames())
    if (std::find(g_luts.begin(), g_luts.end(), n) == g_luts.end()) names.push_back(n);
  for (const std::string& n : g_luts) names.push_back(n.c_str());
  int now = 0;
  for (int i = 1; i < static_cast<int>(names.size()); ++i)
    if (now == 0 && look.lut == names[i]) now = i;
  if (const int p = Stepper("Film stock", names.data(), static_cast<int>(names.size()), now); p >= 0) Run(s, std::string("look lut ") + (p ? names[p] : "none"));
  if (float v = look.lut_amount; now && Slider("Stock strength", v, 0, 1, 1, Format("%.0f", v * 100))) set("lut.amount", v);
  amount("Grain", "grain", look.grain, 0);
  if (look.grain > 0) amount("Grain size", "grain.size", look.grain_size, 0);
  amount("Red edge on lights", "halation", look.halation, 0);
  amount("Vignette", "vignette", look.vignette, 0);
  if (look.vignette > 0) amount("Vignette size", "vignette.size", look.vignette_size);
  constexpr float shapes[] = {0, 4 / 3.f, 1.85f, 2, 2.39f, 2.76f};
  const char* const shape_names[] = {"Whole screen", "4:3", "1.85", "2.00", "2.39", "2.76"};
  int shape = 0;
  for (int i = 1; i < 6; ++i)
    if (std::fabs(look.bars - shapes[i]) < 0.01f) shape = i;
  if (const int p = Stepper("Shape", shape_names, 6, shape); p >= 0) set("bars", shapes[p]);
  Hint("More stocks: put .cube files in Dolly's luts folder. FILES opens it.");
}
template <class Set, class Amount>
void LensRows(const Look& look, const Set& set, const Amount& amount) {
  amount("Glow", "bloom", look.bloom, 0);
  if (look.bloom > 0) {
    amount("How far it reaches", "bloom.size", look.bloom_size, 0);
    amount("Only from bright things", "bloom.from", look.bloom_from);
    amount("Glow warmth", "bloom.warmth", look.bloom_warmth);
  }
  amount("Sun rays", "rays", look.rays, 0);
  if (look.rays > 0) {
    if (float v = look.rays_length; Slider("Ray length", v, 0, 1, 0.5f, Format("%.0f", v * 100))) set("rays.length", v);
    Hint("Turn towards the sun to see them. WORLD moves it.");
    NeedsDepth("Sun rays need");
  }
  amount("Colour fringe", "fringe", look.fringe, 0);
  amount("Bent lines", "bend", look.bend);
}
void LookList(const Stage& s) {
  const Look look = looks::Get();
  const auto set = [&](const char* name, float v) { Run(s, Format("look set %s %.4f", name, v)); };
  // Most of it runs from -1 to 1, with nothing changed in the middle.
  const auto amount = [&](const char* label, const char* name, float v, float low = -1) {
    const float shown = std::round(v * 100);
    if (Slider(label, v, low, 1, 0, Format(low < 0 && shown ? "%+.0f" : "%.0f", shown + 0.f))) set(name, low < 0 && std::fabs(v) < 0.015f ? 0 : v);
  };
  Title("LOOK");
  if (Switch("Look", look.on, "On", "Off")) Run(s, Format("look on %d", !look.on));
  if (!look.on) Hint("Off shows the game's own colours and focus. Nothing you set is lost.");
  static int page = 0;
  const char* const pages[] = {"Focus", "Colour", "Film", "Lens"};
  if (const int p = Choice("Show", pages, 4, page); p >= 0) page = p;
  ImGui::BeginDisabled(!look.on);
  if (page == 0) FocusRows(s, look, set);
  if (page == 1) ColourRows(s, look, set, amount);
  if (page == 2) FilmRows(s, look, set, amount);
  if (page == 3) LensRows(look, set, amount);
  ImGui::EndDisabled();
  Look plain;
  plain.world = look.world;  // that has its own tab
  if (!(look == plain) && Action("Back to the game's own look", kRust)) Run(s, "look reset");
}
// Who skates. The list comes up under its row, and goes again with the choice.
bool g_choosing = false;
void SkaterRow(const Stage& s) {
  Section("SKATER");
  const Row r = Strip("skater", g_choosing);
  const ImU32 ink = g_choosing ? kLight : kInk;
  Label(r, s.lobby ? "Open takes with" : "On the board", ink);
  const float x = r.b.x - kInset * g, t = 6 * g, up = g_choosing ? -t : t;
  const char* const usual = s.lobby ? "Whoever skated it" : "Somebody else";
  if (g_choosing) r.list->AddTriangleFilled({x - 2 * t, r.middle + t * 0.6f}, {x, r.middle + t * 0.6f}, {x - t, r.middle + up * 0.8f}, ink);
  else r.list->AddTriangleFilled({x - 2 * t, r.middle - t * 0.6f}, {x - t, r.middle + up * 0.8f}, {x, r.middle - t * 0.6f}, r.hovered ? kRed : ink);
  Write(r.list, x - 2 * t - 10 * g, r.middle, kText * g, ink, s.skater >= 0 ? kSkaters[s.skater].name : usual, Align::Right);
  if (r.pressed) g_choosing = !g_choosing;
  if (!g_choosing) return;
  if (!s.lobby && !s.swap) return Hint("The career is for your own skater. In Free Skate it can be anybody.");
  // Your own two, then everybody else.
  std::vector<const char*> names;
  std::vector<int> who;
  int chosen = -1, locked = 0;
  if (s.lobby) names.push_back(usual), who.push_back(-1);
  for (int i = 0; i < kSkaterCount; ++i)
    if (s.locked >> i & 1) ++locked;
    else names.push_back(kSkaters[i].name), who.push_back(i);
  for (int i = 0; i < static_cast<int>(who.size()); ++i)
    if (who[i] == s.skater) chosen = i;
  if (const int p = Names("who", names.data(), static_cast<int>(names.size()), chosen); p >= 0 && Run(s, std::string("skater ") + (who[p] < 0 ? "any" : kSkaters[who[p]].id))) g_choosing = false;
  if (locked) Hint(Format("%d more can be unlocked in the career.", locked).c_str());
}

void WorldList(const Stage& s) {
  const World& world = looks::Get().world;
  const auto set = [&](const char* name, float v) { Run(s, Format("look set %s %.4f", name, v)); };
  // Lets go of nothing when it is close to it.
  const auto near_zero = [](float v, float range) { return std::fabs(v) < range * 0.015f ? 0 : v; };
  Title("WORLD");
  SkaterRow(s);
  Section("SUN");
  if (float v = world.sun_turn; Slider("Direction", v, -180, 180, 0, Format(std::fabs(v) < 0.5f ? "0\xC2\xB0" : "%+.0f\xC2\xB0", v))) set("sun.turn", near_zero(v, 180));
  if (float v = world.sun_height; Slider("Height", v, -90, 90, 0, Format(std::fabs(v) < 0.5f ? "0\xC2\xB0" : "%+.0f\xC2\xB0", v))) set("sun.height", near_zero(v, 90));
  const auto lamp = [&](const char* light, float how_bright, const char* warmth, float how_warm) {
    if (float v = how_bright; Slider("Light", v, -4, 4, 0, Format(std::fabs(v) < 0.005f ? "0" : "%+.2f", v))) set(light, near_zero(v, 4));
    if (float v = how_warm; Slider("Warmth", v, -1, 1, 0, Format(std::fabs(v) < 0.005f ? "0" : "%+.0f", v * 100))) set(warmth, near_zero(v, 1));
  };
  lamp("sun.light", world.sun_light, "sun.warmth", world.sun_warmth);
  Section("SKY LIGHT");
  ImGui::PushID("sky");
  lamp("sky.light", world.sky_light, "sky.warmth", world.sky_warmth);
  ImGui::PopID();
  Section("FOG");
  if (Switch("Fog", world.fog != 0, "On", "Off")) set("fog", world.fog ? 0.f : 1.f);
  if (world.fog) {
    if (float v = world.fog_distance; LogSlider("Distance", v, 2, 1000, 120, Metres(v))) set("fog.distance", v);
    NeedsDepth("Fog needs");
    const auto part = [&](const char* label, const char* name, float v, float usual) {
      if (Slider(label, v, 0, 1, usual, Format("%.0f", v * 100))) set(name, v);
    };
    part("Strength", "fog.strength", world.fog_strength, 0.6f);
    part("Red", "fog.red", world.fog_colour[0], 0.72f);
    part("Green", "fog.green", world.fog_colour[1], 0.78f);
    part("Blue", "fog.blue", world.fog_colour[2], 0.84f);
  }
  Section("IN THE PICTURE");
  const auto who = [&](const char* label, const char* name, float hidden) {
    if (Switch(label, hidden != 0, "Hidden", "Shown")) set(name, hidden ? 0.f : 1.f);
  };
  who("People", "no.people", world.no_people);
  who("Cars", "no.cars", world.no_cars);
  who("Skater", "no.skater", world.no_skater);
  if (Switch("Game HUD", !s.hud, "Hidden", "Shown")) Run(s, Format("hud %d", !s.hud));
  Section("TIME");
  if (Switch("Freeze", s.frozen, "On", "Off", Caps("freeze").c_str())) Run(s, Format("freeze %d", !s.frozen));
  float speed = s.speed * 100;
  if (Slider("Game speed", speed, 5, 200, 100, Format("%.0f%%", speed))) Run(s, Format("speed %.3f", speed / 100));
  if (!(world == World{}) && Action("Back to the game's own world", kRust)) Run(s, "look reset world");
}

void QualityList(const Stage& s) {
  const Quality& q = quality::Get();
  const auto set = [&](const char* name, float v) { Run(s, Format("quality set %s %.4f", name, v)); };
  Title("QUALITY");
  const char* names[kPresets + 1];
  for (int i = 0; i < kPresets; ++i) names[i] = kPreset[i].title;
  names[kPresets] = "Your own";
  const int now = PresetOf(q);
  // What was set by hand is a place to start from, not one to step to.
  if (int p = Stepper("Picture", names, kPresets + 1, now < 0 ? kPresets : now); p >= 0) {
    if (p == kPresets) p = now == 0 ? kPresets - 1 : 0;
    Run(s, std::string("quality preset ") + kPreset[p].id);
  }
  Hint(Format("The game runs at %.0f frames a second. Below 60, choose a smaller size.", std::min(ImGui::GetIO().Framerate, 999.f)).c_str());
  Section("THE GAME'S PICTURE");
  constexpr float sizes[] = {100, 125, 150, 175, 200};
  const auto [w, h] = DrawnSize(static_cast<int>(Screen().x), static_cast<int>(Screen().y), q.size);
  std::string size_names[5];
  const char* size_words[5];
  int size = 0;
  for (int i = 0; i < 5; ++i) {
    if (std::fabs(q.size - sizes[i]) < 1) size = i;
    size_names[i] = i ? Format("%.0f%%", sizes[i]) : "Window";
    size_words[i] = size_names[i].c_str();
  }
  if (const int p = Stepper("Drawn at", size_words, 5, size); p >= 0) set("size", sizes[p]);
  if (size) Hint(Format("Drawn at %d x %d and made smaller, which smooths every edge.", w, h).c_str());
  if (Switch("Smooth edges", q.smooth != 0, "On", "Off")) set("smooth", q.smooth != 0 ? 0.f : 1.f);
  const char* const textures[] = {"Game's own", "Sharp", "Sharpest"};
  if (const int p = Stepper("Ground and walls", textures, 3, std::clamp(static_cast<int>(q.textures), 0, 2)); p >= 0) set("textures", static_cast<float>(p));
  if (quality::NeedsRestart()) Hint("Changes when the game is next started.");
  const char* const shadows[] = {"Game's own", "2x finer", "4x finer"};
  if (const int p = Stepper("Shadows", shadows, 3, q.shadows > 3 ? 2 : q.shadows > 1 ? 1 : 0); p >= 0) set("shadows", p == 2 ? 4.f : p + 1.f);
  if (quality::ShadowsStuck()) Hint("Changes when the game is next started.");
  if (float v = q.detail; Slider("Detail far away", v, 1, 8, 1, v < 1.05f ? "Game's own" : Format("%.1fx", v))) set("detail", v < 1.1f ? 1 : v);
  Section("ADDED BY DOLLY");
  const auto part = [&](const char* label, const char* name, float v) {
    if (Slider(label, v, 0, 1, 0, v < 0.005f ? "Off" : Format("%.0f", v * 100))) set(name, v < 0.015f ? 0 : v);
  };
  part("Shade in corners", "shade", q.shade);
  if (q.shade > 0) NeedsDepth("Shade in corners needs");
  part("Light from nearby things", "bounce", q.bounce);
  if (q.bounce > 0 && q.shade <= 0) NeedsDepth("Light from nearby things needs");
  part("Sharpening", "crisp", q.crisp);
  part("Clean skies", "clean", q.clean);
  Hint("This stays on while you skate, with Dolly closed too.");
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
Shelf g_takes{"take", "takes", "TAKES", "take 1", {}}, g_paths{"path", "paths", "CAMERA PATHS", "path 1", {}}, g_looks{"look", "looks", "LOOKS", "look 1", {}};
std::string g_kept_path, g_kept_look;  // as they are on disk
double g_kept_length = -1;  // the take that is safe on disk
std::size_t g_kept_frames = 0;

bool Unsaved(const director::Status& d, const Shelf& f) {
  if (&f == &g_takes) return d.frames && (d.frames != g_kept_frames || d.length != g_kept_length);
  if (&f == &g_paths) return !d.path->keys().empty() && d.path->Save() != g_kept_path;
  return !(looks::Get() == Look{}) && looks::Get().Save() != g_kept_look;
}
enum class Safe { Nothing, No, Yes };
Safe SafeNow(const director::Status& d, const Shelf& f) {
  if (Unsaved(d, f)) return Safe::No;
  const bool there = &f == &g_takes ? d.frames != 0 : &f == &g_paths ? !d.path->keys().empty() : !(looks::Get() == Look{});
  return there ? Safe::Yes : Safe::Nothing;
}
// Undo can bring back the path or the look from before another was opened. Then it is not that other file's any more, and
// saving must not write it there.
struct Opened {
  const Shelf* shelf;
  std::string text, name, kept;
};
std::vector<Opened> g_opened_files;
std::string TextOf(const Shelf& f) { return &f == &g_paths ? director::Get().path->Save() : &f == &g_looks ? looks::Get().Save() : ""; }
void Remember(Opened now) {
  // Only the newest with the same text is ever looked up.
  std::erase_if(g_opened_files, [&](const Opened& o) { return o.shelf == now.shelf && o.text == now.text; });
  if (g_opened_files.size() >= 500) g_opened_files.erase(g_opened_files.begin());
  g_opened_files.push_back(std::move(now));
}
void Remember(const Shelf& f) {
  if (&f != &g_takes) Remember({&f, TextOf(f), f.open, &f == &g_paths ? g_kept_path : g_kept_look});
}
void Kept(const director::Status& d, const Shelf& f) {
  if (&f == &g_takes) g_kept_frames = d.frames, g_kept_length = d.length;
  else (&f == &g_paths ? g_kept_path : g_kept_look) = TextOf(f);
  // The file holds this now, whatever undo brings back.
  for (Opened& o : g_opened_files)
    if (o.shelf == &f && !_stricmp(o.name.c_str(), f.open.c_str())) o.kept = TextOf(f);
  Remember(f);
}
// The file is gone. Undo can still bring back what was in it, but as something without a file.
void Forget(const Shelf& f, const std::string& name) {
  for (Opened& o : g_opened_files)
    if (o.shelf == &f && !_stricmp(o.name.c_str(), name.c_str())) o.name.clear(), o.kept.clear();
}
// With no keys left, or nothing changed, what comes next is a new one, and must not be written over the old file.
void Fresh() {
  if (director::Get().path->keys().empty()) g_paths.open.clear(), g_kept_path.clear();
  if (looks::Get() == Look{}) g_looks.open.clear(), g_kept_look.clear();
}
std::string FreeName(Shelf& f) {
  f.names = director::Names(f.folder);
  for (int i = 1;; ++i)
    if (const std::string next = std::string(f.word) + " " + std::to_string(i); std::none_of(f.names.begin(), f.names.end(), [&](const std::string& n) { return !_stricmp(n.c_str(), next.c_str()); })) return next;
}
bool SaveAs(const Stage& s, Shelf& f, const std::string& name) {
  if (!Run(s, std::string(f.word) + " save " + name)) return false;
  std::snprintf(f.name, sizeof f.name, "%s", name.c_str());
  f.open = name;
  f.asked = -2;
  Kept(director::Get(), f);
  return g_refresh = true;
}
// Saves whatever is not safe yet. A take is always new, so it gets a new name; the others go back to the file they came from.
void SaveAll(const Stage& s) {
  const director::Status d = director::Get();
  if (d.recording) return Say("Stop recording first. [@record]");
  std::vector<std::string> saved;
  for (Shelf* f : {&g_takes, &g_paths, &g_looks}) {
    if (!Unsaved(d, *f)) continue;
    const std::string name = f == &g_takes || f->open.empty() ? FreeName(*f) : f->open;
    if (!SaveAs(s, *f, name)) return;
    saved.push_back(name);
  }
  std::string all;
  for (std::size_t i = 0; i < saved.size(); ++i) all += (i == 0 ? "Saved " : i + 1 == saved.size() ? " and " : ", ") + saved[i];
  const bool something = SafeNow(d, g_takes) != Safe::Nothing || SafeNow(d, g_paths) != Safe::Nothing || SafeNow(d, g_looks) != Safe::Nothing;
  Say(!all.empty() ? all + "." : something ? "Everything is saved already." : "There is nothing to save yet.");
}

// A file that is gone does not keep anything safe.
void CheckKept() {
  static ULONGLONG looked = 0;
  const ULONGLONG now = GetTickCount64();
  if (now < looked + 2000) return;
  looked = now;
  for (Shelf* f : {&g_takes, &g_paths, &g_looks}) {
    if (f->open.empty()) continue;
    const auto names = director::Names(f->folder);
    if (std::any_of(names.begin(), names.end(), [&](const std::string& n) { return !_stricmp(n.c_str(), f->open.c_str()); })) continue;
    Forget(*f, f->open);
    f->open.clear();
    if (f == &g_takes) g_kept_frames = 0, g_kept_length = -1;
    else (f == &g_paths ? g_kept_path : g_kept_look).clear();
    g_refresh = true;
  }
}

void StepBack(const Stage& s, bool back) {
  const std::string path = TextOf(g_paths), look = TextOf(g_looks);
  if (!Run(s, back ? "undo" : "redo")) return;
  for (Shelf* f : {&g_paths, &g_looks}) {
    const std::string now = TextOf(*f);
    if (now == (f == &g_paths ? path : look)) continue;
    const auto o = std::find_if(g_opened_files.rbegin(), g_opened_files.rend(), [&](const Opened& o) { return o.shelf == f && o.text == now; });
    if (o != g_opened_files.rend()) f->open = o->name, (f == &g_paths ? g_kept_path : g_kept_look) = o->kept;
  }
}

// Into the Recycle Bin. A take that is open goes from the screen as well; a path or a look stays, and is not saved any more.
bool Throw(const Stage& s, Shelf& f, const std::string& name) {
  // A recording that could not be saved is not that file, whatever was open before it.
  const bool open = !_stricmp(name.c_str(), f.open.c_str()) && (&f != &g_takes || !Unsaved(director::Get(), f));
  if (!Run(s, std::string("discard ") + f.folder + " " + name)) return false;
  Forget(f, name);
  if (open) {
    f.open.clear();
    if (&f == &g_takes) Run(s, "play 0"), Run(s, "take close"), g_kept_frames = 0, g_kept_length = -1;
    else (&f == &g_paths ? g_kept_path : g_kept_look).clear();
  }
  f.asked = -2;
  Say("\"" + name + "\" is in the Recycle Bin.");
  return g_refresh = true;
}

std::vector<Take::Label> g_labels;  // of the takes, in the order of their names
constexpr int kThrow = 1 << 20;  // asked about, together with the row
void ShelfList(const Stage& s, const director::Status& d, Shelf& f, bool can_save) {
  ImGui::PushID(f.word);
  if (GetTickCount64() > f.asked_at + 4000) f.asked = -2;
  // A double-click is one answer, not two.
  const bool sure = GetTickCount64() > f.asked_at + 600;
  const auto ask = [&](int row) { f.asked = row, f.asked_at = GetTickCount64(); };
  const bool take = &f == &g_takes, unsaved = &f != &g_paths && Unsaved(d, f);  // a path can be had back with undo
  bool save = false;
  const ImVec2 head = ImGui::GetCursorScreenPos();
  Section(f.title);
  if (const Safe safe = SafeNow(d, f); safe != Safe::Nothing)
    Write(ImGui::GetWindowDrawList(), head.x + ImGui::GetContentRegionAvail().x - kInset * g, head.y + 38 * g * 0.56f, 23 * g, safe == Safe::No ? kRed : kInk, safe == Safe::No ? "NOT SAVED" : "SAVED", Align::Right);
  // In the main menu there is something to save only when it was brought along.
  if (!s.lobby || (can_save && Unsaved(d, f))) {
    const Row r = Strip("name", false, false);
    const ImVec2 back = ImGui::GetCursorScreenPos();
    Label(r, "Name");
    const float from = r.a.x + 86 * g, size = kText * g;
    const char* const does = f.asked == -1 ? "Replace it?" : "Save";
    const float wide = Width(size, does) + 2 * 17 * g, left = r.b.x - (kInset - 17) * g - wide;
    Field(r, from, left - 14 * g);
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, false);  // or it could not be given the keyboard
    if (take && g_name_it) ImGui::SetKeyboardFocusHere(), g_name_it = false;
    if (ImGui::InputText("##name", f.name, sizeof f.name)) f.asked = -2;
    ImGui::PopItemFlag();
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
      Kept(d, f);
      g_refresh = true;
    }
  }
  if (s.lobby && f.names.empty()) Hint(take ? "None yet. Record a line while you skate, or add a take somebody sent you." : "None yet.");
  for (int i = 0; i < static_cast<int>(f.names.size()); ++i) {
    ImGui::PushID(i);
    const bool asked = f.asked == i;
    const bool now = !unsaved && !_stricmp(f.names[i].c_str(), f.open.c_str());
    const bool doomed = f.asked == kThrow + i;
    Row r = Strip("open", asked || now || doomed);
    if (doomed) {
      Label(r, "Delete it? Click again.", kLight);
      if (r.pressed && sure) Throw(s, f, f.names[i]);
      ImGui::PopID();
      continue;
    }
    if (!asked) {
      const float w = Width(kText * g, "Delete") + 20 * g, left = r.b.x - 92 * g - w;
      const ImVec2 back = ImGui::GetCursorScreenPos();
      ImGui::SetCursorScreenPos({left, r.a.y});
      if (ImGui::InvisibleButton("throw", {w, r.b.y - r.a.y})) ask(kThrow + i);
      const bool over = ImGui::IsItemHovered();
      ImGui::SetCursorScreenPos(back);
      ImGui::Dummy({});
      if (r.hovered || over || now) Write(r.list, left + w / 2, r.middle, kText * g, now ? kLight : over ? kRed : IM_COL32(0, 34, 46, 120), "Delete", Align::Middle);
      if (over) r.hovered = false;
    }
    float room = asked ? 0 : 182 * g;
    if (s.lobby && take && !asked && i < static_cast<int>(g_labels.size())) {
      const Take::Label& about = g_labels[i];
      const std::string where = (about.place.empty() ? "" : director::Spoken(about.place) + "   ") + Format("%d:%02d", static_cast<int>(about.seconds) / 60, static_cast<int>(about.seconds) % 60);
      Write(r.list, r.b.x - room, r.middle, 0.9f * kText * g, now ? kSkyBlue : IM_COL32(0, 34, 46, 170), where, Align::Right);
      room += Width(0.9f * kText * g, where) + 14 * g;
    }
    r.list->PushClipRect(r.a, {r.b.x - room, r.b.y}, true);
    Label(r, asked ? take ? "The take on screen is not saved. Open anyway?" : "The look on screen is not saved. Open anyway?" : f.names[i].c_str(), asked || now ? kLight : kInk);
    r.list->PopClipRect();
    if (!asked) Write(r.list, r.b.x - kInset * g, r.middle, kText * g, now ? kLight : r.hovered ? kRed : IM_COL32(0, 34, 46, 120), now ? "Opened" : "Open", Align::Right);
    if (r.pressed) {
      if (unsaved && !asked) {
        ask(i);
      } else if (asked && !sure) {
      } else if (take && s.lobby) {
        f.asked = -2;
        if (Run(s, "go " + f.names[i])) {
          std::snprintf(f.name, sizeof f.name, "%s", f.names[i].c_str());
          f.open = f.names[i];
          g_key = -1;
          Kept(director::Get(), f);
        }
      } else if (&f == &g_paths) {
        const Opened before{&f, TextOf(f), f.open, g_kept_path};
        if (Run(s, "path load " + f.names[i])) {
          Remember(before);
          std::snprintf(f.name, sizeof f.name, "%s", f.names[i].c_str());
          f.open = f.names[i];
          g_key = -1;
          Kept(director::Get(), f);
        }
      } else if (const Opened before{&f, TextOf(f), f.open, g_kept_look}; f.asked = -2, (!take || !d.playing || Run(s, "play 0")) && Run(s, std::string(f.word) + " load " + f.names[i])) {
        if (!take) Remember(before);
        std::snprintf(f.name, sizeof f.name, "%s", f.names[i].c_str());
        f.open = f.names[i];
        if (take) g_key = -1;
        Kept(director::Get(), f);
      }
    }
    ImGui::PopID();
  }
  ImGui::PopID();
}
void Refresh() {
  if (!std::exchange(g_refresh, false)) return;
  const std::vector<std::string> before[] = {g_takes.names, g_paths.names, g_looks.names};
  g_labels.clear();
  g_luts = director::Names("luts"), g_takes.names = director::Names("takes"), g_paths.names = director::Names("paths"), g_looks.names = director::Names("looks");
  // A row that was asked about may be another one now.
  if (before[0] != g_takes.names) g_takes.asked = -2;
  if (before[1] != g_paths.names) g_paths.asked = -2;
  if (before[2] != g_looks.names) g_looks.asked = -2;
  for (const std::string& name : g_takes.names) g_labels.push_back(director::About(name));
}
void FilesList(const Stage& s, const director::Status& d) {
  Title("FILES");
  // Somebody may be putting files into the folder just now.
  static ULONGLONG looked = 0;
  if (const ULONGLONG now = GetTickCount64(); now > looked + 2000) looked = now, g_refresh = true;
  if (s.lobby) SkaterRow(s);
  ShelfList(s, d, g_takes, d.frames && !d.recording);
  ShelfList(s, director::Get(), g_paths, !d.path->keys().empty());
  ShelfList(s, director::Get(), g_looks, true);
  Section("FOLDER");
  if (Action("Add files somebody sent you")) Run(s, "add");
  if (Action("Open Dolly's folder")) Run(s, "folder");
}

void ExportList(const Stage& s, const director::Status& d) {
  const exporter::Settings x = exporter::Get();
  Title("EXPORT");
  const char* const parts[] = {"Camera path", "Whole take", "This frame"};
  if (const int p = Choice("Film", parts, 3, x.part); p >= 0) Run(s, Format("export part %d", p));
  const bool frame = x.part == 2;
  // As large as the game draws, or as the window.
  const auto [wide, high] = DrawnSize(static_cast<int>(Screen().x), static_cast<int>(Screen().y), quality::Get().size);
  const bool larger = wide > static_cast<int>(Screen().x), big = larger && x.big;
  if (larger) {
    const std::string window = Format("%.0f x %.0f", Screen().x, Screen().y), drawn = Format("%d x %d", wide, high);
    const char* const sizes[] = {window.c_str(), drawn.c_str()};
    if (const int p = Choice("Size", sizes, 2, x.big); p >= 0) Run(s, Format("export big %d", p));
  }
  if (!frame) {
    const char* const kinds[] = {"MP4 movie", "PNG pictures"};
    if (const int p = Choice("Save as", kinds, 2, x.pictures); p >= 0) Run(s, Format("export pictures %d", p));
    constexpr int rates[] = {24, 25, 30, 50, 60, 120};
    const char* const rate_names[] = {"24", "25", "30", "50", "60", "120"};
    int rate = 4;
    for (int i = 0; i < 6; ++i)
      if (x.fps == rates[i]) rate = i;
    if (const int p = Stepper("Pictures a second", rate_names, 6, rate); p >= 0) Run(s, Format("export fps %d", rates[p]));
  }
  constexpr int moments[] = {1, 4, 8, 16, 32};
  const char* const moment_names[] = {"Off", "Draft", "Good", "Fine", "Finest"};
  int blur = 0;
  for (int i = 0; i < 5; ++i)
    if (x.blur == moments[i]) blur = i;
  if (const int p = Stepper("Motion blur", moment_names, 5, blur); p >= 0) Run(s, Format("export blur %d", moments[p]));
  const std::string size = big ? Format("%d x %d", wide, high) : Format("%.0f x %.0f", Screen().x, Screen().y);
  const int count = exporter::Pictures();
  if (frame) {
    Hint(("What the camera sees now, as a PNG of " + size + ", without the menu. " + Word("frame") + " does it at any time, also while you look around.").c_str());
    if (x.blur > 1 && !d.playing) Hint("Motion blur needs a take on screen.");
    if (Action("Export this frame", kRust)) Run(s, "export start");
  } else if (count) {
    // Seven drawn frames for each moment, 60 a second.
    const double seconds = count * x.blur * 7 / 60.0;
    Hint(Format("%s of film at %s, %d pictures. Takes about %s.", Clock(count / static_cast<double>(x.fps)).c_str(), size.c_str(), count,
                seconds < 90 ? Format("%.0f seconds", std::max(seconds, 1.0)).c_str() : Format("%.0f minutes", seconds / 60).c_str()).c_str());
    // More than H.264 can hold.
    if (!x.pictures && (big ? static_cast<double>(wide) * high : static_cast<double>(Screen().x) * Screen().y) * x.fps > 5.3e8) Hint("At this size and speed the movie is HEVC, which some programs cannot open.");
    if (Action("Export", kRust)) Run(s, "export start");
  } else {
    Hint(((d.frames ? "Add two keys to the camera path first, or film the whole take. " + Word("key") : "Record a line first, or open one under FILES. " + Word("record")) + (d.frames ? " adds a key." : " records.")).c_str());
  }
  Section("FOLDER");
  if (Action("Open the Videos folder")) Run(s, "export folder");
}

void List(const Stage& s, float top, float bottom) {
  const director::Status d = director::Get();
  if (g_out <= 0) return;
  const float edge = 16 * g, foot = 34 * g, width = (g_tab == kSettingsTab || (s.lobby && g_tab == kFilesTab) ? 620 : 480) * g;
  const float x = kMargin * g - edge - (1 - Ease(g_out)) * (width + 80 * g);
  ImGui::SetNextWindowPos({x, top + 10 * g});
  ImGui::SetNextWindowSizeConstraints({width + 130 * g, 0}, {width + 130 * g, bottom - top - 24 * g});
  ImGui::Begin("list", nullptr, (kBare & ~ImGuiWindowFlags_NoResize) | ImGuiWindowFlags_AlwaysAutoResize | (s.flying ? ImGuiWindowFlags_NoInputs : 0));
  ImDrawList* list = ImGui::GetWindowDrawList();
  const ImVec2 at = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
  // Twice, because the picture itself lets a lot through.
  for (int i = 0; i < 2; ++i) Paint(list, art::kPanel, {at.x - 16 * g, at.y + 40 * g}, {at.x + width + 2 * edge + 22 * g, at.y + size.y}, IM_COL32(158, 180, 224, 236));
  ImGui::SetCursorPos({edge, ImGui::GetCursorPosY()});
  ImGui::BeginGroup();
  ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
  // The rows end where the panel does; the room to the right of it is for the title's torn end.
  ImGui::PushClipRect(at, {at.x + size.x, at.y + size.y}, false);
  ImGui::BeginChild("rows", {width, 0}, ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysAutoResize, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | (s.flying ? ImGuiWindowFlags_NoInputs : 0));
  ImGui::PushClipRect({at.x - 40 * g, at.y}, {at.x + size.x, at.y + size.y}, false);
  Refresh();
  if (g_tab == kCameraTab) CameraList(s, d);
  if (g_tab == kPathTab) PathList(s, d);
  if (g_tab == kLookTab) LookList(s);
  if (g_tab == kWorldTab) WorldList(s);
  if (g_tab == kQualityTab) QualityList(s);
  if (g_tab == kFilesTab) FilesList(s, d);
  if (g_tab == kExportTab) ExportList(s, d);
  if (g_tab == kSettingsTab) KeysList();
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
bool InLobby(int tab) { return tab == kFilesTab || tab == kQualityTab || tab == kSettingsTab; }
float Tabs(const Stage& s, const director::Status& d) {
  const float line = std::round(4 * g), height = std::round(50 * g), top = std::round(30 * g - (1 - Ease(g_up)) * 110 * g), room = std::round(30 * g);
  const float wide = Screen().x, middle = top + line + height / 2, size = 30 * g;
  ImDrawList* list = Begin("tabs", {0, top - room}, {wide, height + 2 * line + 2 * room}, !s.flying);
  list->AddRectFilled({0, top}, {wide, top + line}, kRed);
  list->AddRectFilled({0, top + line}, {wide, top + line + height}, kNight);
  list->AddRectFilled({0, top + line + height}, {wide, top + 2 * line + height}, kRed);
  const char* const names[kTabs] = {"CAMERA", "PATH", "LOOK", "WORLD", "QUALITY", "FILES", "EXPORT", "SETTINGS"};
  // A narrow window moves them closer together, so that the other end has room too.
  float words_wide = 0;
  for (const char* name : names) words_wide += Width(size, name, 1.5f * g) + 4 * g;
  const float pad = std::clamp((wide / g - kMargin - kInset - words_wide / g - 500) / (2 * kTabs - 1), 13.f, 31.f);
  float x = (kMargin + kInset - pad) * g;
  for (int i = 0; i < kTabs; ++i) {
    if (s.lobby && !InLobby(i)) continue;
    const float w = Width(size, names[i], 1.5f * g) + 2 * pad * g;
    ImGui::SetCursorScreenPos({x, top + line});
    if (ImGui::InvisibleButton(names[i], {w, height})) g_tab = i, g_refresh = true, StopListening();
    const bool over = ImGui::IsItemHovered(), chosen = i == g_tab && !s.flying;
    if (chosen) {
      Paint(list, art::kScribble, {x + w / 2 - 82 * g, middle - 52 * g}, {x + w / 2 + 82 * g, middle + 50 * g}, IM_COL32(214, 222, 240, 120));
      PaintLong(list, art::kSwatch, {x, top}, {x + w, top + 2 * line + height}, kRed);
    }
    Write(list, x + w / 2, middle, chosen ? 34 * g : size, chosen || over ? kLight : s.flying ? IM_COL32(140, 186, 240, 190) : kSkyBlue, names[i], Align::Middle, 1.5f * g);
    x += w + 4 * g;
  }
  if (s.flying) if (const std::string caps = Caps("pointer"); !caps.empty()) x += 12 * g + Keys(list, x + 12 * g, middle, 20 * g, caps);
  // What the picture is, at the other end.
  const char* const views[] = {"GAME CAMERA", "FREE CAMERA", "CAMERA PATH"};
  std::string text = std::string(views[View(d)]) + Format("  %.0f\xC2\xB0", camera::Current().fov);
  if (s.frozen) text += "  FROZEN";
  if (s.lobby) text = "MAIN MENU";
  float right = wide - (kMargin - 28) * g;
  const float view = Width(size, text, 1.5f * g) + 56 * g, letters = 25 * g;
  // Whether everything is safe on disk. A click saves what is not.
  std::string which, words, caps;
  if (!d.recording) {
    CheckKept();
    for (const Shelf* f : {&g_takes, &g_paths, &g_looks}) {
      const Safe safe = SafeNow(d, *f);
      if (safe != Safe::Nothing && words.empty()) words = "ALL SAVED";
      if (safe == Safe::No) which += (which.empty() ? "" : ", ") + std::string(f == &g_takes ? "TAKE" : f == &g_paths ? "PATH" : "LOOK");
    }
    if (!which.empty()) words = "NOT SAVED: " + which, caps = Caps("save-film");
  }
  const bool unsaved = !which.empty();
  const float star = unsaved ? 0 : 11 * g;
  const auto need = [&] { return Width(letters, words, g) + (caps.empty() ? 0 : Keys(list, 0, 0, 17 * g, caps, true) + 10 * g) + 44 * g + (star > 0 ? 2 * star + 8 * g : 0); };
  // A narrow window leaves out what matters less: which of them, then the keys, then what the picture is.
  const auto tight = [&](float beside) { return !words.empty() && right - beside - 10 * g - need() < x + 8 * g; };
  if (tight(view)) words = unsaved ? "NOT SAVED" : "SAVED";
  if (tight(view)) caps.clear();
  const bool alone = tight(view) && !s.flying;
  if (tight(alone ? 0 : view)) words.clear();
  if (s.flying || (right - view > x && (!alone || words.empty()))) {
    if (s.flying) PaintLong(list, art::kSwatch, {right - view, top}, {right, top + 2 * line + height}, kRed);
    Write(list, right - 28 * g, middle, size, s.flying ? kLight : kSkyBlue, text, Align::Right, 1.5f * g);
    right -= view;
  }
  if (!words.empty()) {
    const float w = need(), left = right - 10 * g - w;
    ImGui::SetCursorScreenPos({left, top + line});
    ImGui::BeginDisabled(!unsaved);
    const bool pressed = ImGui::InvisibleButton("saved", {w, height}), over = ImGui::IsItemHovered();
    ImGui::EndDisabled();
    if (unsaved) PaintLong(list, art::kSwatch, {left, top + 7 * g}, {left + w, top + 2 * line + height - 7 * g}, over ? kRed : kDeepRed);
    float at = left + 22 * g;
    if (star > 0) Paint(list, art::kStar, {at, middle - star}, {at + 2 * star, middle + star}, kSkyBlue), at += 2 * star + 8 * g;
    at += Write(list, at, middle, letters, unsaved ? kLight : kSkyBlue, words, Align::Left, g);
    if (!caps.empty()) Keys(list, at + 10 * g, middle, 17 * g, caps);
    if (pressed) SaveAll(s);
    right = left;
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
Tool Button(ImDrawList* list, float x, float middle, float height, const std::string& key, const char* name, Lamp lamp = Lamp::Off) {
  const bool lit = lamp == Lamp::On;
  const std::string_view text(name, ImGui::FindRenderedTextEnd(name) - name);
  const float size = 25 * g, pad = 18 * g, keys = key.empty() ? 0 : Keys(list, 0, 0, 18 * g, key, true) + 9 * g, words = Width(size, text, g);
  const float w = keys + words + 2 * pad;
  ImGui::SetCursorScreenPos({x, middle - height / 2});
  const bool pressed = ImGui::InvisibleButton(name, {w, height}), over = ImGui::IsItemHovered();
  if (lit) PaintLong(list, art::kSwatch, {x, middle - height / 2 + g}, {x + w, middle + height / 2 - g}, kRed);
  if (lamp == Lamp::Under) list->AddRectFilled({x + pad, middle + 15 * g}, {x + w - pad, middle + 18 * g}, ImGui::GetColorU32(kLight));
  if (!key.empty()) Keys(list, x + pad, middle, 18 * g, key);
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
  const auto button = [&](const std::string& key, const char* name, Lamp lamp = Lamp::Off) {
    const Tool t = Button(list, x, middle, height, key, name, lamp);
    x = t.end;
    return t.pressed;
  };
  if (button(Caps("record"), d.recording ? "STOP##record" : "RECORD##record", d.recording ? Lamp::On : Lamp::Off)) Do(s, "record");
  ImGui::BeginDisabled(!d.frames || d.recording);
  if (button(Caps(s.flying ? "pause" : "play"), d.playing && !d.paused ? "PAUSE##play" : "PLAY##play", d.playing && !d.paused ? Lamp::On : Lamp::Off)) Do(s, "play");
  ImGui::BeginDisabled(!d.playing);
  if (button(Caps("stop"), "STOP")) Do(s, "stop");
  ImGui::EndDisabled();
  ImGui::BeginDisabled(d.path->keys().size() < 2);
  if (button(Caps("cinematic"), "CINEMATIC")) Do(s, "cinematic");
  ImGui::EndDisabled();
  if (button("", "LOOP", d.loop ? Lamp::Under : Lamp::Off)) Run(s, Format("loop %d", !d.loop));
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
  const char* const does[] = {"key", "undo", "redo"};
  float right = wide - (kMargin - pad) * g;
  for (int i = 2; i >= 0; --i) {
    const std::string caps = Caps(does[i]);
    right -= (caps.empty() ? 0 : Keys(list, 0, 0, 18 * g, caps, true) + 9 * g) + Width(25 * g, names[i], g) + 36 * g;
    ImGui::BeginDisabled(d.recording || (i == 0 && !d.frames));
    if (Button(list, right, middle, height, caps, names[i]).pressed) Do(s, does[i]);
    ImGui::EndDisabled();
  }
  need = (clock_end + 12 * g + wide - right) * whole / g;
  g = whole;
}

// Another take is shown whole.
void FitSpan(const director::Status& d) {
  if (d.frames == g_span_frames && d.length == g_span_length) return;
  g_span = g_span_now = {0, std::max(d.length, 0.001)};
  g_span_frames = d.frames, g_span_length = d.length;
}
// By key: around the playhead, or around the middle when that is somewhere else.
void ZoomTimeline(const director::Status& d, double factor) {
  if (!d.frames || d.recording) return Say(d.recording ? "Stop recording first. [@record]" : "Record a line first. [@record]");
  FitSpan(d);
  const double time = d.playing && g_span.Holds(d.clock) ? d.clock : g_span.At(0.5);
  g_span.Zoom(factor, time, g_span.Part(time), std::max(d.length, 0.001));
}

// The whole take in small, with the part the timeline shows. Drag that, or click where to go. True while the pointer is on it.
bool Overview(const director::Status& d, ImDrawList* list, float left, float width, float top, float bottom, double length) {
  ImGui::SetCursorScreenPos({left - 14 * g, top});
  ImGui::InvisibleButton("overview", {width + 28 * g, bottom - top});
  const bool over = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  const float least = 18 * g, middle = std::round((top + bottom) / 2), half = std::round(3 * g);
  const auto x = [&](double t) { return left + static_cast<float>(t / length) * width; };
  const auto ends = [&] {
    // Never too small to take hold of.
    const float wide = std::max(x(g_span_now.to) - x(g_span_now.from), least), from = std::clamp((x(g_span_now.from) + x(g_span_now.to) - wide) / 2, left, left + width - wide);
    return ImVec2(from, from + wide);
  };
  const float mouse = ImGui::GetIO().MousePos.x;
  const double under = (mouse - left) / width * length;
  static double grip = 0;  // where it was taken hold of, from its middle
  if (ImGui::IsItemActivated()) {
    const ImVec2 now = ends();
    grip = mouse < now.x || mouse > now.y ? 0 : under - g_span.At(0.5);
    g_span.Move(under - grip - g_span.At(0.5), length);
  } else if (held && ImGui::GetIO().MouseDelta.x != 0) {
    g_span.Move(under - grip - g_span.At(0.5), length);
    g_span_now = g_span;
  }
  list->AddRectFilled({left, middle - half}, {left + width, middle + half}, IM_COL32(70, 14, 22, 255));
  const ImVec2 now = ends();
  list->AddRectFilled({now.x, middle - half}, {now.y, middle + half}, over || held ? IM_COL32(240, 226, 224, 255) : IM_COL32(196, 160, 160, 255));
  const auto mark = [&](double t, ImU32 colour) { list->AddRectFilled({std::round(x(t)) - g, middle - half - 2 * g}, {std::round(x(t)) + g, middle + half + 2 * g}, colour); };
  for (const Key& key : d.path->keys()) mark(std::min(key.time, length), IM_COL32(255, 204, 92, 255));
  if (d.playing) mark(d.clock, IM_COL32_WHITE);
  if (over || held) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  return over || held;
}

void Timeline(const Stage& s, const director::Status& d, ImDrawList* list, ImVec2 a, ImVec2 b) {
  const float left = a.x, width = b.x - a.x, lane = std::round(a.y + 66 * g), half = std::round(16 * g), ruler = a.y + 24 * g;
  const double length = std::max(d.length, 0.001);
  // Of the picture before: the time, whether a take was shown, and whether its playhead was on the timeline.
  static double clock = 0;
  static bool played = false, followed = false;
  static bool panning = false;
  g_on_timeline = false;
  PaintLong(list, art::kStroke, {left - 26 * g, lane - half - 3 * g}, {b.x + 26 * g, lane + half + 3 * g}, IM_COL32(70, 14, 22, 255), 0.06f, 0.06f);
  if (!d.frames || d.recording) {
    g_dragging = -1;
    g_scrubbing = panning = played = false;
    Write(list, (a.x + b.x) / 2, lane, 26 * g, kLight, d.recording ? "RECORDING" : "Record a line, or open a saved take under FILES", Align::Middle);
    return;
  }
  FitSpan(d);
  const ImGuiIO& io = ImGui::GetIO();
  const ImVec2 mouse = io.MousePos;
  // The page turns with the playhead, unless they went to look at something else while it plays.
  // Nor under a key that is being dragged.
  if (d.playing && !g_scrubbing && g_dragging < 0 && (!played || (std::fabs(d.clock - clock) > 1e-6 && (followed || d.paused)))) g_span.Show(d.clock, length);
  clock = d.clock, played = d.playing;
  const float low = g_span.Whole(length) ? b.y : b.y - 18 * g;  // room for the overview
  ImGui::SetCursorScreenPos({a.x - 14 * g, a.y});
  ImGui::InvisibleButton("timeline", {width + 28 * g, low - a.y});
  const bool hovered = ImGui::IsItemHovered(), started = ImGui::IsItemActivated(), held = ImGui::IsItemActive();
  g_on_timeline = hovered || held || panning;
  if (low < b.y && Overview(d, list, left, width, low, b.y, length)) g_on_timeline = true;
  if (g_on_timeline && io.MouseWheel != 0) {
    if (io.KeyShift) g_span.Move(-0.15 * io.MouseWheel * g_span.size(), length);
    else {
      const double part = std::clamp(static_cast<double>((mouse.x - left) / width), 0.0, 1.0);
      g_span.Zoom(std::pow(0.8, io.MouseWheel), g_span_now.At(part), part, length);
    }
  }
  if (hovered && ImGui::IsMouseClicked(2)) panning = true;
  panning = panning && ImGui::IsMouseDown(2);
  // Both, so that a zoom on its way goes on.
  const auto move = [&](float part) {
    const double by = part * g_span_now.size();
    g_span.Move(by, length), g_span_now.Move(by, length);
  };
  if (panning) move(-io.MouseDelta.x / width);
  // Held past an end, it goes on that way.
  if (held && (g_scrubbing || (g_dragging >= 0 && ImGui::IsMouseDragging(0, 3 * g)))) {
    const float past = mouse.x < left - 14 * g ? mouse.x - left + 14 * g : mouse.x > b.x + 14 * g ? mouse.x - b.x - 14 * g : 0;
    move(std::clamp(past / (40 * g), -1.f, 1.f) * io.DeltaTime);
  }
  const double glide = 1 - std::exp(-io.DeltaTime / 0.05);
  g_span_now.from += (g_span.from - g_span_now.from) * glide, g_span_now.to += (g_span.to - g_span_now.to) * glide;
  if (std::fabs(g_span.from - g_span_now.from) + std::fabs(g_span.to - g_span_now.to) < 1e-3 * g_span.size()) g_span_now = g_span;
  if (g_dragging < 0) followed = g_span.Holds(d.clock);
  const Span shown = g_span_now;
  const auto x = [&](double t) { return left + static_cast<float>(shown.Part(t)) * width; };
  const auto star = [&](double t) { return x(std::min(t, length)); };  // a key after the end of a shorter take waits there

  // Marks no closer than 90 pixels.
  double step = 0.05;
  for (const double candidate : {0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0}) {
    step = candidate;
    if (step / shown.size() * width >= 90 * g) break;
  }
  for (int i = static_cast<int>(std::ceil(shown.from / step - 1e-6)); i * step <= shown.to + 1e-6; ++i) {
    const double t = i * step;
    list->AddRectFilled({std::round(x(t)), ruler - 9 * g}, {std::round(x(t)) + std::round(2 * g), ruler + 12 * g}, IM_COL32(222, 200, 198, 130));
    const int minutes = static_cast<int>(t + 1e-6) / 60;
    const std::string text = step < 1 ? Format(step < 0.1 ? "%d:%05.2f" : "%d:%04.1f", minutes, std::fabs(t - 60 * minutes)) : Format("%d:%02d", minutes, static_cast<int>(t + 0.5) % 60);
    if (x(t) + 10 * g + Width(19 * g, text) < b.x) Write(list, x(t) + 8 * g, ruler - g, 19 * g, IM_COL32(236, 208, 204, 255), text);
  }
  const float head = std::round(x(d.clock));
  if (d.playing && head > left - 26 * g) {
    list->PushClipRect({left - 30 * g, a.y}, {std::min(head, b.x + 30 * g), b.y}, true);
    PaintLong(list, art::kStroke, {left - 26 * g, lane - half - 3 * g}, {b.x + 26 * g, lane + half + 3 * g}, IM_COL32(196, 178, 176, 255), 0.06f, 0.06f);
    list->PopClipRect();
  }

  const auto& keys = d.path->keys();
  const int count = static_cast<int>(keys.size());
  const float r = 15 * g;
  int near_key = -1;
  for (int i = 0; i < count; ++i)
    if (hovered && std::fabs(mouse.x - star(keys[i].time)) < r && std::fabs(mouse.y - lane) < r + 5 * g) near_key = i;
  const double under = std::clamp(shown.At(std::clamp(static_cast<double>((mouse.x - left) / width), 0.0, 1.0)), 0.0, length);
  if (started) {
    if (near_key >= 0) Pick(keys, keys[near_key].time), g_dragging = near_key, g_drag_time = g_drag_from = keys[near_key].time, g_tab = kPathTab;
    else g_scrubbing = true;
  }
  // Undo or Del while it is held can give its place to another key.
  if (g_dragging >= 0 && (g_dragging >= count || std::fabs(keys[g_dragging].time - g_drag_from) > 1e-6)) g_dragging = -1;
  if (held) {
    if (g_dragging >= 0 && ImGui::IsMouseDragging(0, 3 * g)) g_drag_time = under;
    if (g_scrubbing && (started || std::fabs(under - d.clock) > 1e-4)) Scrub(s, under);
  } else {
    if (g_dragging >= 0 && g_dragging < count && std::fabs(g_drag_time - keys[g_dragging].time) > 1e-6 && Run(s, Format("key move %d %.6f", g_dragging, g_drag_time)))
      Pick(keys, g_drag_time);
    g_dragging = -1;
    g_scrubbing = false;
  }
  if (near_key >= 0 || g_dragging >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

  if (d.playing && head > left - 2 && head < b.x + 2) {
    list->AddRectFilled({head - 2 * g, a.y + 8 * g}, {head + 2 * g, std::min(low, b.y - 8 * g)}, IM_COL32_WHITE);
    list->AddTriangleFilled({head - 9 * g, a.y + 6 * g}, {head + 9 * g, a.y + 6 * g}, {head, a.y + 19 * g}, IM_COL32_WHITE);
  }
  // Each key is a star.
  list->PushClipRect({left - 28 * g, a.y}, {b.x + 28 * g, b.y}, true);
  for (int i = 0; i < count; ++i) {
    const bool chosen = i == g_key;
    const float size = (chosen ? 20 : i == near_key ? 18 : 15) * g;
    const ImVec2 c{star(i == g_dragging ? g_drag_time : keys[i].time), lane};
    Paint(list, art::kStar, {c.x - size - 3 * g, c.y - size - 3 * g}, {c.x + size + 3 * g, c.y + size + 3 * g}, IM_COL32(40, 8, 14, 255));
    Paint(list, art::kStar, {c.x - size, c.y - size}, {c.x + size, c.y + size}, chosen ? IM_COL32(255, 204, 92, 255) : IM_COL32_WHITE);
  }
  list->PopClipRect();
}

float Bottom(const Stage& s) {
  const director::Status d = director::Get();
  const ImVec2 screen = Screen();
  const float line = std::round(4 * g), strip = s.lobby ? 0 : std::round(50 * g), band = std::round(104 * g), foot = std::round(52 * g), gap = std::round(5 * g);
  const float whole = line + strip + band + gap + line + gap + foot;
  const float top = std::round(screen.y - whole + (1 - Ease(g_up)) * whole);
  ImDrawList* list = Begin("bottom", {0, top}, {screen.x, whole}, !s.flying);
  float y = top;
  list->AddRectFilled({0, y}, {screen.x, y + line}, kRed);
  y += line;
  if (!s.lobby) {
    list->AddRectFilled({0, y}, {screen.x, y + strip}, kNight | IM_COL32_A_MASK);
    Transport(s, d, list, y, strip);
  }
  y += strip;
  list->AddRectFilled({0, y}, {screen.x, y + band}, kRed);
  // The name, set like the one on the title screen.
  const float big = 80 * g, little = 24 * g, name = Width(big, "DOLLY"), right = screen.x - kMargin * g;
  Write(list, right - name, y + 41 * g, big, kLight, "DOLLY");
  Write(list, right - name, y + 86 * g, little, kLight, "PROJECT 8", Align::Left, (name - Width(little, "PROJECT 8")) / 8);
  if (s.lobby) Write(list, kMargin * g, y + band / 2, 30 * g, kLight, "Open a take, and Dolly takes you to where it was recorded.");
  else Timeline(s, d, list, {kMargin * g, y}, {right - name - 86 * g, y + band});
  y += band;
  list->AddRectFilled({0, y}, {screen.x, y + gap}, kNight);
  y += gap;
  list->AddRectFilled({0, y}, {screen.x, y + line}, kRed);
  y += line;
  list->AddRectFilled({0, y}, {screen.x, y + gap}, kNight);
  y += gap;
  list->AddRectFilled({0, y}, {screen.x, screen.y}, IM_COL32(0, 0, 0, 255));

  struct Prompt {
    std::string keys;
    const char* does;
  };
  std::vector<Prompt> prompts;
  // What belongs together shares a place: "Z/C ROLL".
  const auto prompt = [&](const char* one, const char* other, const char* does) {
    const std::string a = Caps(one), b = other ? Caps(other) : "";
    if (!a.empty() || !b.empty()) prompts.push_back({a + (a.empty() || b.empty() ? "" : "/") + b, does});
  };
  const auto walk = [&] {
    const std::string move[] = {Caps("fly-forward"), Caps("fly-left"), Caps("fly-back"), Caps("fly-right")};
    if (std::none_of(std::begin(move), std::end(move), [](const std::string& m) { return m.empty(); })) prompts.push_back({move[0] + ' ' + move[1] + ' ' + move[2] + ' ' + move[3], "MOVE"});
  };
  if (s.lobby) {
    prompt("full-screen", nullptr, "FULL SCREEN");
  } else if (s.flying) {
    prompt("pointer", nullptr, "MENU");
    prompts.push_back({"MOUSE", "LOOK"});
    walk();
    prompt("fly-up", "fly-down", "UP/DOWN");
    prompt("fly-fast", "fly-slow", "FAST/SLOW");
    prompt("speed-down", "speed-up", "SPEED");
    prompts.push_back({"WHEEL", "ZOOM"});
    prompt("roll-left", "roll-right", "ROLL");
    prompt("level", nullptr, "LEVEL");
    prompt("key", nullptr, "ADD KEY");
  } else {
    if (g_on_timeline) {
      prompts.push_back({"WHEEL", "ZOOM"});
      prompts.push_back({"SHIFT WHEEL/MIDDLE_MOUSE", "SIDEWAYS"});
      prompt("zoom-all", nullptr, "WHOLE TAKE");
    } else {
      prompts.push_back({"RIGHT_MOUSE", "LOOK"});
      walk();
    }
    prompt("step-back", "step-forward", "STEP");
    prompt("prev-key", "next-key", "KEYS");
    prompt("camera-view", nullptr, "PATH VIEW");
    prompt("save-film", nullptr, "SAVE");
    prompt("palette", nullptr, "SEARCH");
  }
  if (!s.lobby) prompt("hide", nullptr, "HIDE");
  prompt("free-camera", nullptr, "CLOSE");
  const int count = static_cast<int>(prompts.size());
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

// What was just recorded is safe, on a brush stroke at the top.
void KeptSign(const Stage& s) {
  const ULONGLONG now = GetTickCount64();
  if (s.clean) g_kept_until = 0;  // a cinematic, or everything hidden
  if (now >= g_kept_until) return;
  const float in = Ease(std::min(1.f, (now - g_kept_since) / 280.f)), out = std::min(1.f, (g_kept_until - now) / 350.f);
  ImDrawList* list = ImGui::GetForegroundDrawList();
  ImGui::PushStyleVar(ImGuiStyleVar_Alpha, in * out);
  const float big = 54 * g, little = 28 * g, star = 27 * g, words = Width(big, "RECORDING SAVED", 1.5f * g), wide = words + 2 * star + 22 * g;
  const float x = std::round((Screen().x - wide) / 2 - (1 - in) * 90 * g), y = std::round(196 * g);
  const float from = x - 74 * g, to = x + wide + 74 * g;
  PaintLong(list, art::kBlack, {from + 34 * g, y + 22 * g}, {to - 6 * g, y + 122 * g}, IM_COL32(255, 255, 255, 235));
  PaintLong(list, art::kHeader, {from, y - 41 * g}, {to + 60 * g, y + 41 * g}, kRed, 0.1f, 0.6f);
  Paint(list, art::kStar, {x, y - star}, {x + 2 * star, y + star}, kLight);
  Write(list, x + 2 * star + 22 * g, y, big, kLight, "RECORDING SAVED", Align::Left, 1.5f * g);
  float line = y + 60 * g, at = x + 4 * g;
  Write(list, at, line, little, kLight, g_kept_name);
  Write(list, x + wide, line, little, kSkyBlue, Clock(g_kept_seconds), Align::Right);
  // What can be done with it.
  line += 40 * g;
  const auto offer = [&](const char* id, const char* does) {
    const std::string caps = Caps(id);
    if (caps.empty()) return;
    at += Keys(list, at, line, little * 0.75f, caps) + 9 * g;
    at += Write(list, at, line, little * 0.9f, kGrey, does) + 26 * g;
  };
  offer("free-camera", "FILM IT");
  offer("discard", "DISCARD");
  ImGui::PopStyleVar();
}

// The last message, like the game's "PRESS START TO SKIP", and the running recording while the menu is closed.
void Signs(const Stage& s, float bottom) {
  KeptSign(s);
  const director::Status d = director::Get();
  const bool said = GetTickCount64() < g_said_until;
  const exporter::Status film = exporter::Now();
  if (!said && !film.running && (!d.recording || s.open || s.clean)) return;
  ImDrawList* list = ImGui::GetForegroundDrawList();
  const float size = 28 * g;
  // Words, with what stands in brackets drawn as keys.
  const auto line = [&](float x, float y, const std::string& text, bool measure) {
    const float start = x;
    for (std::size_t i = 0; i < text.size();) {
      const bool key = text[i] == '[';
      const std::size_t end = std::min(text.find(key ? ']' : '[', i), text.size());
      const std::string part = text.substr(i + key, end - i - key);
      if (key) {
        const std::string caps = part[0] == '@' ? Caps(part.substr(1)) : part;
        if (!caps.empty()) x += Keys(list, x, y, size * 0.8f, caps, measure);
      } else x += measure ? Width(size, part) : Write(list, x, y, size, kLight, part);
      i = end + key;
    }
    return x - start;
  };
  if (film.running) {
    // Only on the screen, never in the film.
    const std::string text = Format("EXPORTING %d%%   %d of %d%s   ", film.done * 100 / std::max(film.all, 1), film.done, film.all, film.left < 0 ? "" : ("   " + Clock(film.left).substr(0, Clock(film.left).size() - 3) + " left").c_str()) + "[@stop] STOP";
    const float w = line(0, 0, text, true), y = Screen().y - 60 * g, left = (Screen().x - w) / 2;
    PaintLong(list, art::kSwatch, {left - 44 * g, y - 27 * g}, {left + w + 44 * g, y + 27 * g}, kRed);
    line(left, y, text, false);
  } else if (said) {
    const float w = line(0, 0, g_said, true), y = bottom - 46 * g, x = (Screen().x - w) / 2;
    PaintLong(list, art::kBlack, {x - 44 * g, y - 25 * g}, {x + w + 44 * g, y + 25 * g}, IM_COL32(255, 255, 255, 225));
    line(x, y, g_said, false);
  }
  if (d.recording && !s.open && !s.clean) {
    const std::string text = "REC " + Clock(d.clock);
    const float x = (kMargin - 22) * g, y = 60 * g, w = Width(size, "REC 0:00.00") + 44 * g;
    PaintLong(list, art::kSwatch, {x, y - 25 * g}, {x + w, y + 25 * g}, kRed);
    Digits(list, x + 22 * g, y, size, kLight, text);
    line(x + w + 12 * g, y, "[@record]", false);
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
  if (!ok || reply.rfind("note: ", 0) == 0) {
    std::string why = reply.substr(ok ? 6 : 7);
    if (!why.empty()) why[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(why[0])));
    if (!why.empty() && std::isalnum(static_cast<unsigned char>(why.back()))) why += '.';
    Say(why);
  }
  return ok;
}

// Something was opened or saved without the menu: from the main menu's trip into a level, or by a program.
void Noticed(const std::string& line) {
  const auto is = [&](Shelf& f, const std::string& start) {
    if (line.rfind(start, 0) != 0) return;
    f.open = line.substr(start.size());
    Kept(director::Get(), f);
    g_refresh = true;
  };
  for (Shelf* f : {&g_takes, &g_paths, &g_looks}) is(*f, std::string(f->word) + " load "), is(*f, std::string(f->word) + " save ");
  is(g_takes, "go ");
}

bool HasSigns() {
  const director::Status d = director::Get();
  if (d.note != g_last_note) {
    g_last_note = d.note;
    if (!d.note.empty()) Say(d.note);
  }
  if (const std::string note = exporter::Now().note; note != g_last_export) {
    g_last_export = note;
    if (!note.empty()) Say(note);
  }
  return d.recording || GetTickCount64() < std::max(g_said_until, g_kept_until);
}

void Frame(const Stage& s) {
  static bool recording = false;
  Fresh();
  const director::Status d = director::Get();
  const bool before = std::exchange(recording, d.recording);
  if (d.recording && !before) g_takes.open.clear(), g_kept_until = 0;
  if (!before || d.recording) return;
  // However it ended. The rest of Dolly goes away, unless the take is being shown already.
  if (!d.playing) Run(s, "menu 0");
  if (!d.note.empty()) Say(d.note);  // why it ended by itself; closing the menu took that away
  if (!d.frames || d.length < 0.5) return d.note.empty() ? Say("That was too short to keep. [@record] records again.") : static_cast<void>(0);
  const std::string name = FreeName(g_takes);
  if (!SaveAs(s, g_takes, name)) return;
  g_kept_name = name;
  g_kept_name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(g_kept_name[0])));
  g_kept_seconds = d.length;
  g_kept_since = GetTickCount64();
  g_kept_until = g_kept_since + 7000;
}

void Do(const Stage& s, std::string_view id, bool repeat) {
  const director::Status d = director::Get();
  const auto is = [&](auto... names) { return ((id == names) || ...); };
  if (repeat && !is("step-back", "step-forward", "prev-key", "next-key", "speed-up", "speed-down", "zoom-in", "zoom-out")) return;
  if (s.lobby && !is("free-camera", "discard", "stop", "save-film", "save-film-as", "open-film", "settings", "quality", "full-screen")) {
    if (s.open || is("record", "cinematic")) Say("Open a take first. Dolly takes you to where it was recorded.");
    return;
  }
  // For what is done with the pointer.
  const auto show = [&](int tab) {
    if (!s.open) Run(s, "menu 1");
    Run(s, "fly 0");
    g_tab = tab;
    g_refresh = true;
    g_fly_after = false;
  };
  if (is("free-camera")) Run(s, s.open ? "menu 0" : "menu 1");
  else if (is("record")) Run(s, d.recording ? "rec 0" : "rec 1");
  else if (is("cinematic")) d.frames || d.path->keys().size() < 2 ? static_cast<void>(Run(s, "cinematic")) : Say("Open or record a take first. [@record]");
  else if (is("discard")) {
    if (GetTickCount64() < g_kept_until && !d.recording) g_kept_until = 0, Throw(s, g_takes, g_kept_name);
    else if (s.open) Say("FILES has a Delete for every take.");
  } else if (is("stop")) {
    if (d.recording || d.playing) Run(s, d.recording ? "rec 0" : d.cinematic ? "cinematic" : "play 0");
  } else if (is("pause", "play")) {
    if (d.recording) Say("Stop recording first. [@record]");
    else Run(s, !d.playing ? "play 1" : d.paused ? "pause 0" : "pause 1");
  } else if (is("freeze")) Run(s, s.frozen ? "freeze 0" : "freeze 1");
  else if (is("pointer")) Run(s, s.flying ? "fly 0" : "fly 1");
  else if (is("hide")) Run(s, "hide");
  else if (is("frame")) Run(s, "export frame");
  else if (is("level")) Run(s, "level");
  else if (is("speed-up", "speed-down")) {
    if (Run(s, Format("flyspeed %.4f", std::clamp(is("speed-up") ? s.fly_speed * 1.25f : s.fly_speed / 1.25f, 0.1f, 100.f))) && !s.clean)
      Say(Format("Flying speed: %.1f m/s", std::clamp(is("speed-up") ? s.fly_speed * 1.25f : s.fly_speed / 1.25f, 0.1f, 100.f)));
  } else if (is("time-slower", "time-faster")) {
    constexpr float steps[] = {0.05f, 0.1f, 0.25f, 0.5f, 0.75f, 1, 1.25f, 1.5f, 2};
    float next = s.speed;
    if (is("time-faster")) {
      for (int i = 8; i >= 0; --i) if (steps[i] > s.speed + 0.004f) next = steps[i];
    } else for (const float v : steps) if (v < s.speed - 0.004f) next = v;
    if (Run(s, Format("speed %.3f", next)) && !s.clean) Say(Format("Game speed: %.0f%%", next * 100));
  } else if (is("key", "place-key")) AddKey(s);
  else if (is("remove-key")) {
    const auto& keys = d.path->keys();
    if (keys.empty()) return Say("There are no keys to remove.");
    // The next key goes where this one was.
    const double at = keys.back().time;
    RemoveKey(s, static_cast<int>(keys.size()) - 1);
    if (d.playing) Scrub(s, at);
  } else if (is("unkey")) {
    const int here = KeyAt(d), chosen = here >= 0 ? here : s.open && !s.flying && g_tab == kPathTab ? g_key : -1;
    if (chosen < 0) Say("There is no key here. [@prev-key] [@next-key] jump to one.");
    else RemoveKey(s, chosen);
  } else if (is("prev-key", "next-key")) JumpToKey(s, is("next-key"));
  else if (is("step-back", "step-forward")) Scrub(s, (d.playing ? d.clock : 0) + (is("step-back") ? -1 : 1) / 60.0);
  else if (is("to-start", "to-end")) Scrub(s, is("to-start") ? 0 : d.length);
  else if (is("zoom-in", "zoom-out")) ZoomTimeline(d, is("zoom-in") ? 0.7 : 1 / 0.7);
  else if (is("zoom-all")) ZoomTimeline(d, 1e9);
  else if (is("camera-view")) View(d) == 2 ? static_cast<void>(Run(s, "view own")) : LookThroughPath(s);
  else if (is("undo", "redo")) StepBack(s, is("undo"));
  else if (is("save-film")) SaveAll(s);
  else if (is("save-film-as")) show(kFilesTab), g_name_it = true;
  else if (is("open-film")) show(kFilesTab);
  else if (is("settings")) show(kSettingsTab);
  else if (is("palette")) {
    if (PaletteOpen()) {
      ClosePalette();
      if (std::exchange(g_fly_after, false)) Run(s, "fly 1");
      return;
    }
    const bool flew = s.flying;
    show(g_tab);
    g_fly_after = flew;
    OpenPalette();
  } else if (is("full-screen")) Run(s, "fullscreen");
  else if (is("loop")) Run(s, d.loop ? "loop 0" : "loop 1");
  else if (is("hud")) Run(s, s.hud ? "hud 0" : "hud 1");
  else if (is("clear-path")) Run(s, "path clear");
  else if (is("tab-camera")) show(kCameraTab);
  else if (is("tab-path")) show(kPathTab);
  else if (is("tab-look")) show(kLookTab);
  else if (is("tab-world")) show(kWorldTab);
  else if (is("quality")) show(kQualityTab);
  else if (is("export")) show(kExportTab);
  else if (is("look")) Run(s, looks::Get().on ? "look on 0" : "look on 1");
}

void Closed() {
  g_fresh = true;
  g_said_until = 0;
  g_fly_after = false;
  StopListening();
  ClosePalette();
}

void Draw(const Stage& stage, float scale) {
  g = scale;
  if (g_fresh) {
    ImGui::ClearActiveID();
    ++g_opened;
    g_dragging = -1;
    g_scrubbing = g_fresh = false;
    g_up = g_out = 0;
  }
  // Undo and redo can take the chosen key away or give its place to another.
  if (const auto& keys = director::Get().path->keys(); g_key >= 0 && (g_key >= static_cast<int>(keys.size()) || std::fabs(keys[g_key].time - g_key_time) > 1e-6)) Pick(keys, g_key_time);
  if (stage.lobby && !InLobby(g_tab)) g_tab = kFilesTab, g_refresh = true;
  const float step = ImGui::GetIO().DeltaTime / 0.22f;
  g_up = stage.open ? std::min(1.f, g_up + step) : 0;
  g_out = stage.open ? std::clamp(g_out + (stage.flying ? -step : step), 0.f, 1.f) : 0;
  if (stage.flying || stage.looking) StopListening(), ImGui::SetWindowFocus(nullptr);  // a name being typed must not hold on to the keys
  float bottom = Screen().y - 60 * g;
  if (stage.open) {
    const float top = Tabs(stage, director::Get()), whole = 224 * g;
    List(stage, top, Screen().y - whole);  // before the band, so a typed time belongs to the key it was typed for
    bottom = Bottom(stage);
    const bool searching = PaletteOpen();
    Palette(stage);
    if (searching && !PaletteOpen() && std::exchange(g_fly_after, false) && camera::Free()) Run(stage, "fly 1");
  }
  Signs(stage, bottom);
}
}  // namespace dolly::ui
