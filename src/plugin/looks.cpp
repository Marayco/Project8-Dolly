#include "plugin/looks.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <sstream>

#include "plugin/camera.h"
#include "plugin/director.h"
#include "plugin/effects.h"

namespace dolly::looks {
namespace {
Look g_look;
float g_focus = 5;

bool UseLut(const std::string& name, std::string& problem) {
  if (name.empty() || name == "none") return g_look.lut.clear(), effects::SetLut(nullptr), true;
  const auto names = director::Names("luts");
  std::string text;
  auto lut = std::make_shared<Lut>();
  if (std::find(names.begin(), names.end(), name) == names.end() || !director::ReadFile(director::Folder() / "luts" / (name + ".cube"), text)) return problem = "The lookup table could not be opened.", false;
  if (!lut->Load(text, problem)) return false;
  effects::SetLut(std::move(lut));
  g_look.lut = name;
  return true;
}
}  // namespace

const Look& Get() { return g_look; }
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
    g_look = {};
    effects::SetLut(nullptr);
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
      if (!UseLut(lut, problem)) g_look.lut.clear(), effects::SetLut(nullptr);
    }
  } else if (sub != "show") {
    problem = "look on, focus, skater, set, lut, reset, save, load or show";
  }
  reply = problem.empty() ? g_look.Save() : "error: " + problem;
  return true;
}

void Frame(PPCContext& ctx, double clock) {
  effects::Settings s;
  s.look = g_look;
  s.active = g_look.on && (g_look.focus || g_look.Grades());
  s.focus = g_look.on && g_look.focus;
  if (s.active) {
    const camera::Shot shot = camera::Current();
    s.fov = shot.fov;
    camera::Planes(s.near_plane, s.far_plane);
    s.seed = static_cast<float>(std::fmod(std::floor(clock * 24) * 0.137, 7.0));  // new grain 24 times a second
    if (s.focus) {
      Vec3 at;
      float skater = g_focus;
      if (director::SkaterAt(ctx, at)) skater = std::max(Dot(at + Vec3{0, 0.9f, 0} - shot.position, ToBasis(shot.angles).back * -1.f), 0.3f);
      const float usual = g_look.on_skater ? skater : g_look.distance;
      if (!director::PathFocus(usual, g_focus)) g_focus = usual;
      s.distance = g_focus;
    }
  }
  effects::Set(s);
}

void Leave() { effects::Set({}); }
}  // namespace dolly::looks
