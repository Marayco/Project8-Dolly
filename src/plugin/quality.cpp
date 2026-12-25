#include "plugin/quality.h"

#include <windows.h>

#include <cmath>
#include <filesystem>
#include <sstream>
#include <string>
#include <string_view>

#include "plugin/director.h"
#include "plugin/effects.h"
#include "plugin/guest.h"
#include "plugin/shadows.h"

namespace dolly::quality {
namespace {
constexpr std::uint32_t kSmallest = 0x826E5F94;  // things that cover less of the screen than this are left out

Quality g_quality = kPreset[1].quality;
bool g_left = false;
int g_started = 0;  // how sharp the textures were when the game made its samplers

// ---- the port's settings, through the runtime's own exports. The two results come back in memory, a pointer first.
struct Setting {
  const char* name;
  std::string own, put;
  bool found = false, changed = false;
};
Setting g_width{"thps_p8.native_output_width"}, g_height{"thps_p8.native_output_height"};
using RegistryFn = void* (*)();
using FindFn = void* (*)(void* registry, void* result, const std::string_view* name);
using TextFn = void* (*)(void* setting, void* result);
using SetFn = void* (*)(void* registry, void* result, const std::string_view* name, const std::string_view* value);
RegistryFn g_registry = nullptr;
FindFn g_find = nullptr;
TextFn g_text = nullptr;
SetFn g_set = nullptr;

#define SV "V?$basic_string_view@DU?$char_traits@D@std@@@"
bool Bind() {
  static const bool bound = [] {
    const HMODULE base = GetModuleHandleW(L"rexbase.dll");
    if (!base) return false;
    g_registry = reinterpret_cast<RegistryFn>(GetProcAddress(base, "?GetSettingsRegistry@rex@@YAAEAVSettingsRegistry@1@XZ"));
    g_find = reinterpret_cast<FindFn>(GetProcAddress(base, "?Find@SettingsRegistry@rex@@UEBA?AV?$expected@PEAVSettingBase@rex@@UError@2@@std@@" SV "4@@Z"));
    g_text = reinterpret_cast<TextFn>(GetProcAddress(base, "?GetText@SettingBase@rex@@QEBA?AV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@XZ"));
    g_set = reinterpret_cast<SetFn>(GetProcAddress(base, "?SetText@SettingsRegistry@rex@@UEAA?AV?$expected@XUError@rex@@@std@@" SV "4@0@Z"));
    return g_registry && g_find && g_text && g_set;
  }();
  return bound;
}
#undef SV
bool Look(Setting& s, std::string& text) {
  if (!Bind()) return false;
  void* result[64] = {};
  const std::string_view name(s.name);
  g_find(g_registry(), result, &name);
  // A setting starts with the address of its functions; an error does not start with the address of anything like that.
  void* functions = nullptr;
  SIZE_T got = 0;
  HMODULE owner = nullptr;
  if (!result[0] || !ReadProcessMemory(GetCurrentProcess(), result[0], &functions, sizeof functions, &got) || !functions ||
      !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(functions), &owner))
    return false;
  alignas(std::string) char room[sizeof(std::string) + 64];
  g_text(result[0], room);
  text = *reinterpret_cast<std::string*>(room);  // a number, short enough to sit in the string itself, so nothing is left to free
  return true;
}
void Write(const Setting& s, const std::string& text) {
  void* result[64] = {};
  const std::string_view name(s.name), value(text);
  g_set(g_registry(), result, &name, &value);
}
// An empty text means the game's own.
void Put(Setting& s, const std::string& text) {
  if (!s.found) {
    if (!Look(s, s.own)) return;
    s.found = true;
    s.put = s.own;
  }
  const std::string& want = text.empty() ? s.own : text;
  if (want == s.put) return;
  Write(s, s.put = want);
  s.changed = true;
}

// ---- how far away small things are drawn
float g_own_smallest = 0, g_put_smallest = -1;
void Smallest(float times) {
  float now = 0;
  if (!guest::ReadFloat(kSmallest, now)) return;
  if (now != g_put_smallest) g_own_smallest = now;  // the game's own
  if (!(g_own_smallest > 0 && g_own_smallest < 1)) return;
  const float want = g_own_smallest / times;
  if (want != now && guest::WriteFloat(kSmallest, want)) guest::ReadFloat(kSmallest, g_put_smallest);
}

std::filesystem::path File() {
  const std::filesystem::path folder = director::Folder();
  if (folder.empty()) return folder;
  std::error_code ignored;
  std::filesystem::create_directories(folder, ignored);
  return folder / "quality.txt";
}
}  // namespace

const Quality& Get() { return g_quality; }
bool ShadowsStuck() { return g_quality.shadows > 1 && shadows::Stuck(); }
bool NeedsRestart() { return static_cast<int>(g_quality.textures) != g_started || (g_started && !effects::Slanted()); }

void Load() {
  std::string text;
  if (const auto file = File(); !file.empty() && director::ReadFile(file, text)) g_quality = {}, g_quality.Load(text);  // what an older file does not name stays off
  effects::SetSlant(g_started = static_cast<int>(g_quality.textures));
  shadows::Set(static_cast<int>(g_quality.shadows));
}

bool Command(const std::string& line, std::string& reply) {
  std::istringstream in(line);
  std::string word, sub, name;
  if (!(in >> word) || word != "quality") return false;
  in >> sub >> name;
  const Quality before = g_quality;
  float v = 0;
  bool ok = sub == "show";
  if (sub == "preset") {
    for (const Preset& p : kPreset)
      if (name == p.id) g_quality = p.quality, ok = true;
  } else if (sub == "set" && in >> v) {
    ok = g_quality.Set(name, v);
  }
  if (!ok) return reply = "error: say quality preset game, high, best or extreme, or quality set and size, textures, shadows, detail, smooth, shade, bounce, clean or crisp", true;
  reply = g_quality.Save();
  effects::SetSlant(static_cast<int>(g_quality.textures));
  shadows::Set(static_cast<int>(g_quality.shadows));
  if (!(g_quality == before))
    if (const auto file = File(); file.empty() || !director::WriteFile(file, reply)) reply = "note: It works, but could not be saved for next time.";
  return true;
}

void Frame(int width, int height) {
  if (g_left) return;
  const auto [w, h] = DrawnSize(width, height, g_quality.size);
  const bool own = std::fabs(g_quality.size - 100) < 0.5f;
  if (own || w > 0) Put(g_width, own ? "" : std::to_string(w)), Put(g_height, own ? "" : std::to_string(h));
  Smallest(g_quality.detail);
}

void Leave() {
  g_left = true;
  for (Setting* s : {&g_width, &g_height})
    if (s->changed) Put(*s, "");
  Smallest(1);
}

std::string Describe() {
  std::string out = g_quality.Save();
  for (Setting* s : {&g_width, &g_height}) {
    std::string now;
    out += std::string(s->name) + (Look(*s, now) ? " = " + now : " not found") + ", own " + s->own + "\n";
  }
  float smallest = 0;
  guest::ReadFloat(kSmallest, smallest);
  return out + "sharp samplers " + std::to_string(effects::Slanted()) + "\nsmallest " + std::to_string(smallest) + ", own " + std::to_string(g_own_smallest) + "\n" + shadows::Describe();
}
}  // namespace dolly::quality
