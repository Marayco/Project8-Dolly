#include "plugin/looks.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <sstream>

#include "core/stock.h"
#include "plugin/camera.h"
#include "plugin/director.h"
#include "plugin/effects.h"
#include "plugin/guest.h"
#include "plugin/quality.h"
#include "plugin/world.h"

namespace dolly::looks {
namespace {
constexpr std::uint32_t kInFrontend = 0x821C6840;  // the script command InFrontend: in the menus outside a level
Look g_look;
float g_focus = 5;
float g_shape = 16 / 9.f;  // of the picture, width by height
bool g_left = false;  // the game goes on for a few frames after Dolly let go of it

bool UseLut(const std::string& name, std::string& problem) {
  if (name.empty() || name == "none") return g_look.lut.clear(), effects::SetLut(nullptr), true;
  const auto names = director::Names("luts");
  std::string text;
  auto lut = std::make_shared<Lut>();
  // Somebody's own table goes before one of Dolly's with the same name.
  const bool own = std::find(names.begin(), names.end(), name) != names.end();
  if (!own && Stock(name, *lut)) return effects::SetLut(std::move(lut)), g_look.lut = name, true;
  if (!own || !director::ReadFile(director::Folder() / "luts" / (name + ".cube"), text)) return problem = "The lookup table could not be opened.", false;
  if (!lut->Load(text, problem)) return false;
  effects::SetLut(std::move(lut));
  g_look.lut = name;
  return true;
}
}  // namespace

const Look& Get() { return g_look; }
bool Put(const Look& look) {
  const bool same = look.lut == g_look.lut;
  const std::string lut = look.lut;
  g_look = look;
  if (std::string ignored; !same && !UseLut(lut, ignored)) return g_look.lut.clear(), effects::SetLut(nullptr), false;
  return true;
}
float FocusNow() { return g_focus; }

bool Command(const std::string& line, std::string& reply) {
  std::istringstream in(line);
  std::string word, sub, name, problem;
  if (!(in >> word) || word != "look") return false;
  in >> sub;
  const auto rest = [&] {
    std::string all;
    std::getline(in >> std::ws, all);
    return all;
  };
  int on = 0;
  std::filesystem::path file;
  if (sub == "on" || sub == "focus" || sub == "skater") {
    if (in >> on) (sub == "on" ? g_look.on : sub == "focus" ? g_look.focus : g_look.on_skater) = on != 0;
    else problem = "say 0 or 1";
  } else if (sub == "set") {
    LookField field;
    float v = 0;
    in >> name;
    float* at = Find(g_look, name, &field);
    if (!at) problem = "there is no such setting";
    else if (!(in >> v) || !std::isfinite(v)) problem = "say a number";
    else *at = std::clamp(v, field.low, field.high);
  } else if (sub == "lut") {
    UseLut(rest(), problem);
  } else if (sub == "reset") {
    // Each of the two tabs puts back its own.
    if (in >> name && name == "world") g_look.world = {};
    else {
      const World world = g_look.world;
      g_look = {};
      g_look.world = world;
      effects::SetLut(nullptr);
    }
  } else if (sub == "save") {
    if (director::FileFor("looks", rest(), file, problem) && !director::WriteFile(file, g_look.Save())) problem = "The look could not be saved.";
  } else if (sub == "load") {
    std::string text;
    Look next;
    if (!director::FileFor("looks", rest(), file, problem)) {
    } else if (!director::ReadFile(file, text)) problem = "The look could not be opened.";
    else if (next.Load(text, problem)) {
      const std::string lut = next.lut;
      g_look = next;
      // A look without its table is still most of the look.
      if (!UseLut(lut, problem)) {
        g_look.lut.clear(), effects::SetLut(nullptr);
        return reply = "note: Opened, but without its colour table " + lut + ", which could not be read.", true;
      }
    }
  } else if (sub != "show") {
    problem = "look on, focus, skater, set, lut, reset, save, load or show";
  }
  reply = problem.empty() ? g_look.Save() : "error: " + problem;
  return true;
}

void SetShape(int width, int height) {
  if (width > 0 && height > 0) g_shape = static_cast<float>(width) / height;
}
void Frame(PPCContext& ctx, double clock, bool world) {
  if (g_left) return;
  effects::Settings s;
  // Switched off, the look leaves the world as it was set.
  if (g_look.on) s.look = g_look;
  else s.look.world = g_look.world;
  s.focus = g_look.on && g_look.focus;
  s.fog = g_look.world.fog != 0;
  // Menus and loading screens have no corners, and nothing on them wants sharpening.
  if (world) s.crisp = quality::Get().crisp, s.clean = quality::Get().clean, s.smooth = quality::Get().smooth != 0;
  // Behind some of its menus the game draws a skater and then covers him: his shade would show through.
  if (world && !guest::Call(ctx, kInFrontend, {}).r3) s.shaded = quality::Get().shade, s.bounce = quality::Get().bounce;
  s.active = s.focus || s.fog || s.shaded > 0 || s.bounce > 0 || s.crisp > 0 || s.clean > 0 || s.smooth || s.look.Grades();
  if (s.active) {
    const camera::Shot shot = camera::Current();
    s.fov = shot.fov;
    camera::Planes(s.near_plane, s.far_plane);
    s.seed = static_cast<float>(std::fmod(std::floor(clock * 24) * 0.137, 7.0));  // new grain 24 times a second
    if (Vec3 to; s.look.rays > 0 && world::Sun(to)) {
      const Basis b = ToBasis(shot.angles);
      const float ahead = Dot(b.back, to) * -1, half = std::tan(shot.fov * kPi / 360);
      if (ahead > 0.05f) {
        s.sun_x = 0.5f + 0.5f * Dot(b.right, to) / (ahead * half);
        s.sun_y = 0.5f - 0.5f * Dot(b.up, to) / (ahead * half) * g_shape;
        // Beside the picture it still shines in, less the further away it is.
        const float beside = std::max({-s.sun_x, s.sun_x - 1, -s.sun_y, s.sun_y - 1, 0.f});
        s.sun = std::clamp((ahead - 0.05f) / 0.3f, 0.f, 1.f) * std::clamp(1 - beside / 0.8f, 0.f, 1.f);
      }
    }
    if (s.focus) {
      Vec3 at;
      float skater = g_focus;
      if (director::SkaterAt(ctx, at)) {
        const Vec3 to = at + Vec3{0, 0.9f, 0} - shot.position;
        skater = Dot(to, ToBasis(shot.angles).back * -1.f);
        if (skater < 0.3f) skater = std::max(std::sqrt(Dot(to, to)), 0.3f);  // behind the camera
      }
      const float usual = g_look.on_skater ? skater : g_look.distance;
      if (!director::PathFocus(usual, g_focus)) g_focus = usual;
      s.distance = g_focus;
    }
  }
  effects::Set(s);
  world::Frame(ctx, g_look.world);
}

void Leave(PPCContext& ctx) {
  g_left = true;
  effects::Set({});
  world::Frame(ctx, {});
}
}  // namespace dolly::looks
