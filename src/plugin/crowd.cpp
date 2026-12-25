#include "plugin/crowd.h"

#include <algorithm>
#include <map>
#include <string>
#include <utility>

#include "plugin/body.h"
#include "plugin/guest.h"
#include "plugin/looks.h"
#include "plugin/world.h"

namespace dolly::crowd {
using namespace game;
namespace {
constexpr std::uint32_t kPeople = 0xD9746362, kVehicles = 0xE47F1B79;  // kinds of part
constexpr std::uint32_t kSetHidden = 0x8221E5D8;                       // (object, hidden)
constexpr double kEvery = 1 / 31.0;                                    // seconds between two poses of one of them; the rest is blended

std::uint32_t Number(std::uint32_t at) {
  std::uint32_t v = 0;
  return guest::ReadU32(at, v) ? v : 0;
}
// Skaters are people too. The game's own way of hiding everyone leaves out these names, and so does Dolly.
bool IsSkater(std::uint32_t object) {
  const std::uint32_t name = Number(object + kName);
  return name < 0xC || name == 0x5B8AB877 || name == 0x41639CE5 || name == 0xAE319179;
}

std::vector<std::uint32_t> With(PPCContext& ctx, std::uint32_t part) {
  std::vector<std::uint32_t> out;
  const std::uint32_t manager = Number(kObjectManager);
  if (!manager) return out;
  for (std::uint32_t c = guest::Call(ctx, kFirstComponent, {manager, part}).r3, i = 0; c && i < 4096; ++i, c = Number(c + kNext))
    if (const std::uint32_t object = Number(c + kOwner)) out.push_back(object);
  return out;
}

struct Someone {
  Role role;
  std::uint32_t object;
};
std::vector<Someone> Here(PPCContext& ctx) {
  std::vector<Someone> all;
  for (const std::uint32_t o : People(ctx)) all.push_back({Role::Person, o});
  for (const std::uint32_t o : Cars(ctx)) all.push_back({Role::Car, o});
  return all;
}
bool Meet(PPCContext& ctx, const Someone& one, Body& body, Actor& actor) {
  actor = {Number(one.object + kName), Number(one.object + kKind), 0, 2166136261u, 0, one.role};
  if (!body.Find(ctx, one.object, actor.skeleton)) return false;
  actor.bones = body.bones;
  return true;
}

// ---- recording
struct Watched {
  Body body;
  std::uint32_t name = 0;
  std::size_t actor = 0;
  double last = -1;
  bool known = false, here = false;
};
std::map<std::uint32_t, Watched> g_watched;
std::vector<std::uint32_t> g_was;  // which object each actor of the take was, while it is this session's own recording

// ---- playing
struct StandIn {
  Body body;
  Actor like;
  int actor = -1;       // whom it plays now
  bool paused = false;  // by Dolly
  bool hidden = false;  // was already, before Dolly
  bool here = false;
};
std::map<std::uint32_t, StandIn> g_cast;

void SetPaused(std::uint32_t object, bool on) {
  const std::uint32_t flags = Number(object + kFlags);
  guest::WriteU32(object + kFlags, on ? flags | kPaused : flags & ~kPaused);
}

int Likeness(const Actor& want, std::size_t index, std::uint32_t object, const StandIn& s) {
  if (s.like.role != want.role || s.like.skeleton != want.skeleton || s.like.bones != want.bones) return 0;
  if (index < g_was.size() && g_was[index] == object && s.like.name == want.name) return 5;
  return s.like.name == want.name ? 4 : s.like.kind == want.kind ? 2 : 1;
}
}  // namespace

std::vector<std::uint32_t> People(PPCContext& ctx) {
  std::vector<std::uint32_t> all = With(ctx, kPeople);
  std::erase_if(all, IsSkater);
  return all;
}
std::vector<std::uint32_t> Cars(PPCContext& ctx) { return With(ctx, kVehicles); }

void StartRecording() { g_watched.clear(), g_was.clear(); }

void Record(PPCContext& ctx, Take& take, double time) {
  take.peopled = true;
  for (auto& [object, w] : g_watched) w.here = false;
  static std::vector<Matrix> pose;
  for (const Someone& one : Here(ctx)) {
    Watched& w = g_watched[one.object];
    w.here = true;
    if (const std::uint32_t name = Number(one.object + kName); !w.known || w.name != name || !w.body.Alive()) {
      if (w.known) take.cast.Away(w.actor, time);
      w = {.name = name, .here = true};
      Actor actor;
      if (!Meet(ctx, one, w.body, actor)) continue;
      w.known = true;
      w.actor = take.cast.Enter(actor);
      g_was.resize(w.actor + 1);
      g_was[w.actor] = one.object;
    }
    if (w.body.Hidden() && !world::Hides(one.object)) {
      take.cast.Away(w.actor, time);
      w.last = -1;
    } else if (w.last < 0 || time - w.last >= kEvery) {
      pose.clear();
      if (w.body.Read(pose)) take.cast.Add(w.actor, time, pose.data()), w.last = time;
    }
  }
  std::erase_if(g_watched, [&](auto& w) {
    if (!w.second.here && w.second.known) take.cast.Away(w.second.actor, time);
    return !w.second.here;
  });
}

void Show(PPCContext& ctx, const Take& take, double time) {
  if (!take.peopled) return;
  const World& want = looks::Get().world;
  for (auto& [object, s] : g_cast) s.here = false;
  for (const Someone& one : Here(ctx)) {
    const auto [it, fresh] = g_cast.try_emplace(one.object);
    StandIn& s = it->second;
    if (fresh || !s.body.Alive() || s.like.name != Number(one.object + kName)) {
      const StandIn was = std::exchange(s, {});
      if (!Meet(ctx, one, s.body, s.like)) s.body = {};
      const std::uint32_t flags = Number(one.object + kFlags);
      // The same one with another body, or with none yet: what it was before Dolly still holds.
      if (!fresh && was.like.name == s.like.name && (flags & kPaused)) s.paused = was.paused, s.hidden = was.hidden;
      else s.hidden = (flags & kHidden) != 0 && !world::Hides(one.object);
    }
    if (!(Number(one.object + kFlags) & kPaused)) SetPaused(one.object, true), s.paused = true;
    s.here = true;
  }
  std::erase_if(g_cast, [](const auto& s) { return !s.second.here; });

  static std::vector<std::vector<Matrix>> poses;
  static std::vector<char> seen;
  poses.resize(take.cast.size());
  seen.assign(take.cast.size(), 0);
  for (std::size_t i = 0; i < take.cast.size(); ++i) seen[i] = take.cast.At(i, time, poses[i]);
  for (auto& [object, s] : g_cast) {
    if (s.actor >= static_cast<int>(seen.size()) || (s.actor >= 0 && !seen[s.actor])) s.actor = -1;
    if (s.actor >= 0) seen[s.actor] = 2;
  }
  // The likest first, so that nobody takes the place of someone who fits better.
  for (int like = 5; like; --like)
    for (std::size_t i = 0; i < seen.size(); ++i) {
      if (seen[i] != 1) continue;
      for (auto& [object, s] : g_cast)
        if (s.actor < 0 && s.body.object && Likeness(take.cast.actor(i), i, object, s) >= like) {
          s.actor = static_cast<int>(i), seen[i] = 2;
          break;
        }
    }
  for (auto& [object, s] : g_cast) {
    const bool wanted = s.actor >= 0 && !(s.like.role == Role::Person ? want.no_people : want.no_cars);
    if (s.body.object && s.body.Hidden() == wanted) guest::Call(ctx, kSetHidden, {object, wanted ? 0u : 1u});
    if (wanted) s.body.Show(ctx, poses[s.actor].data(), false);
  }
}

void PutBack(PPCContext& ctx) {
  for (auto& [object, s] : g_cast)
    if (s.body.object) s.body.PutBack(ctx);
}

void EndPlaying(PPCContext& ctx) {
  std::vector<std::uint32_t> here;
  if (!g_cast.empty())
    for (const Someone& one : Here(ctx)) here.push_back(one.object);
  for (auto& [object, s] : g_cast) {
    // After a change of level somebody else can be at the same place in memory.
    if (std::find(here.begin(), here.end(), object) == here.end() || Number(object + kName) != s.like.name) continue;
    if (s.paused) SetPaused(object, false);
    if (((Number(object + kFlags) & kHidden) != 0) != s.hidden) guest::Call(ctx, kSetHidden, {object, s.hidden ? 1u : 0u});
  }
  g_cast.clear();
}

void Forget() {
  g_was.clear();
  for (auto& [object, s] : g_cast) s.actor = -1;
}

bool Playing() { return !g_cast.empty(); }

std::string Describe() {
  int playing = 0;
  for (const auto& [object, s] : g_cast) playing += s.actor >= 0;
  return std::to_string(g_cast.size()) + " here, " + std::to_string(playing) + " in the picture";
}
}  // namespace dolly::crowd
