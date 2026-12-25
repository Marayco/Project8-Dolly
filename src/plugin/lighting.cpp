#include "plugin/lighting.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

#include "plugin/body.h"
#include "plugin/guest.h"
#include "plugin/skater.h"
#include "plugin/values.h"

namespace dolly::lighting {
namespace {
// ---- the title's own
constexpr std::uint32_t kTriggers = 0x8276F26C, kWatchers = 0x8275E1C4;  // where something happens, and who sets it off
constexpr std::uint32_t kLights = 0x82778F20;                             // a list of {light, name}, then how many
constexpr std::uint32_t kLitObjects = 0x82778EB0, kFade = 0x822FE5B8;     // everybody the lights fade on, and how
constexpr std::uint32_t kInsideShape = 0x822D4658, kView = 0x82322960;
constexpr std::uint32_t kAddEffect = 0x822953A8, kChangeEffect = 0x82295448, kRemoveEffect = 0x822954E8, kChangeSky = 0x822933D8;
// ---- names, as checksums
constexpr std::uint32_t kSkater = 0x57525413, kCamera = 0xC4E311FA;  // sorts of watchers
constexpr std::uint32_t kViewport = 0x9FD29151, kName = 0xA1DC81F9, kTime = 0x906B67BA, kOn = 0xF649D637;
constexpr std::uint32_t kBloom = 0xD65FFF17, kBloomOf = 0xFC637734, kMoreBloom = 0xD419414E, kMoreBloomOf = 0x7AF7059A, kColours = 0xEB759935, kColoursOf = 0x2FB6E070;
constexpr std::uint32_t kSkyOf = 0x5D34245C;
constexpr std::uint32_t kNow = 0xC777A691, kOutside = 0xC45DE82C, kNothing = 0xA1934E80;  // sets of effects: the one in use, the usual one, none
constexpr std::uint32_t kIndoor = 0xEC6542D3, kOutdoor = 0xE3714DC1, kGroup1 = 0x9740E633, kGroup4 = 0xE72A12BC, kEverybody = 0x8AEBF027;  // sets of lights
constexpr std::uint32_t kGarage = 0x1478B4C0, kCentre = 0xDDD786BD, kFactory = 0xC1AFD82C, kPool = 0x8275B3C0, kGym = 0x9038ED32, kStudio = 0xA6D157D6, kTraining = 0x9C1C6FD6;

struct Area {
  std::uint32_t script;   // what the title runs when somebody comes or goes
  std::uint32_t effects;  // for the picture; 0 when it only changes the light on people
  std::uint32_t lights;   // for people
  bool by_skater;         // the picture goes by the skater, not by the camera
  bool more_bloom;
};
constexpr Area kAreas[] = {
    {0x309FF15D, kGarage, kIndoor, true, true},     // Suburbia
    {0xEDF63B57, 0, kGroup4, false, false},         // Skate Park
    {0x6153633B, kCentre, kGroup1, false, false},   // Capitol
    {0xB09E8D4D, 0, kGroup4, false, false},         // City Park
    {0x817697D0, 0, kGroup4, false, false},
    {0x69C1D18A, 0, kGroup4, false, false},         // Fun Park
    {0x5829CB17, 0, kGroup4, false, false},
    {0xFE5EC0A3, 0, kGroup4, false, false},
    {0x3BF9FE2D, 0, kGroup4, false, false},
    {0x9D8EF599, 0, kGroup4, false, false},
    {0xBE7EDBFC, kFactory, kGroup1, false, false},  // Factory
    {0xFD16A508, 0, kGroup4, false, false},         // School
    {0xCCFEBF95, 0, kGroup4, false, false},
    {0x4C3D7862, kPool, kGroup1, false, false},
    {0xF1D83516, kGym, kGroup1, false, false},
    {0x21777F65, kStudio, kGroup1, false, true},   // where the career films
    {0x1470D2D3, kTraining, kGroup1, false, false},  // where the career begins
    {0x2598C84E, 0, kOutdoor, false, false},
    {0x83EFC3FA, 0, kOutdoor, false, false},
    {0x4648FD74, 0, kOutdoor, false, false},
    {0xE03FF6C0, 0, kOutdoor, false, false},
    {0xD1D7EC5D, 0, kOutdoor, false, false},
    {0x77A0E7E9, 0, kOutdoor, false, false},
    {0x81E89700, 0, kOutdoor, false, false},
    {0x279F9CB4, 0, kOutdoor, false, false},
};

std::uint32_t At(std::uint32_t address) {
  std::uint32_t v = 0;
  return address && guest::ReadU32(address, v) ? v : 0;
}
const Area* Of(std::uint32_t trigger) {
  const std::uint32_t script = At(trigger + 0xA8);
  const auto a = std::find_if(std::begin(kAreas), std::end(kAreas), [&](const Area& a) { return a.script == script; });
  return script && a != std::end(kAreas) ? a : nullptr;
}

// What lights a place: the smallest area around it wins, as one inside another is the more particular.
struct Light {
  const Area* picture = nullptr;
  std::uint32_t people = 0;
  float picture_size = 0, people_size = 0;
};
void Add(Light& light, const Area& a, std::uint32_t shape, bool skater) {
  float box[8];
  if (!guest::ReadFloats(shape, box, 8)) return;
  const float size = (box[4] - box[0]) * (box[5] - box[1]) * (box[6] - box[2]);
  if (a.effects && a.by_skater == skater && (!light.picture || size < light.picture_size)) light.picture = &a, light.picture_size = size;
  if (a.lights && skater && (!light.people || size < light.people_size)) light.people = a.lights, light.people_size = size;
}
Light Around(PPCContext& ctx, const Vec3& p, bool skater) {
  Light light;
  // The title reads the place from its own memory. Below what is running now is room for it.
  const std::uint32_t at = ((static_cast<std::uint32_t>(ctx.r1) - 0x100) & ~15u) + 0x60;
  const float place[4] = {p.x, p.y, p.z, 1};
  std::uint32_t t = At(kTriggers);
  for (int i = 0; t && i < 4096; ++i, t = At(t + 0xB0)) {
    const Area* a = Of(t);
    const std::uint32_t shape = a ? At(t + 0xBC) : 0;
    if (shape && guest::WriteFloats(at, place, 4) && (guest::Call(ctx, kInsideShape, {shape, at}).r3 & 0xFF)) Add(light, *a, shape, skater);
  }
  return light;
}
// As the title sees it: what its own skater or camera is in.
Light Own(std::uint32_t sort) {
  Light light;
  std::uint32_t w = At(kWatchers);
  for (int i = 0; w && i < 1024; ++i, w = At(w + 0x74)) {
    if (At(w + 0x20) != sort) continue;
    std::uint32_t in = At(w + 0x78);
    for (int k = 0; in && k < 64; ++k, in = At(in + 8))
      if (const Area* a = Of(At(in))) Add(light, *a, At(At(in) + 0xBC), sort == kSkater);
    break;
  }
  return light;
}

// ---- the picture
const Area* g_area = nullptr;  // what Dolly set; none: as it is outside
bool g_set = false;            // Dolly set something, and the title does not know
bool g_added = false;          // the second bloom is Dolly's own
bool g_ending = false;         // on the way back to the title's own
ULONGLONG g_until = 0;         // when the last change is through. The title eases by the real clock, also while the game stands still
Vec3 g_skater, g_camera;
int g_changes = 0, g_again = 0;

std::uint32_t Effect(PPCContext& ctx, std::uint32_t name) {
  const std::uint32_t view = guest::Call(ctx, kView, {0, 1}).r3, list = At(At(view + 0x130));
  std::uint32_t e = At(list);
  for (int i = 0; list && e && e != list && i < 64; ++i, e = At(e))
    if (At(e + 0x14) == name) return e;
  return 0;
}
// What the effects are on their way to. Differs from what Dolly asked for once the title has asked for something else.
using Asked = std::array<std::uint32_t, 16>;
Asked g_asked{};
Asked AskedNow(PPCContext& ctx) {
  Asked a{};
  int n = 0;
  for (const std::uint32_t name : {kBloom, kColours}) {
    const std::uint32_t to = At(Effect(ctx, name) + 0xC);
    for (int i = 0; i < 7; ++i) a[n++] = to ? At(to + 0x14 + i * 4) : 0;
  }
  const std::uint32_t more = Effect(ctx, kMoreBloom);
  a[n++] = more, a[n] = more ? At(At(more + 0xC) + 0x18) : 0;
  return a;
}

void Change(PPCContext& ctx, std::uint32_t effect, std::uint32_t to, float seconds, bool stay_on = false) {
  if (!to) return;
  Values v(ctx);
  v.Number(kViewport, 0).Name(kName, effect).Real(kTime, seconds).All(to);
  if (stay_on) v.Number(kOn, 1);
  guest::Call(ctx, kChangeEffect, {v.at(), 0});
}
// The title's own script does the same with these, one after the other.
void Put(PPCContext& ctx, std::uint32_t set, std::uint32_t more, float seconds) {
  if (!set) return;
  for (const auto& [effect, part] : {std::pair{kBloom, kBloomOf}, {kColours, kColoursOf}, {0xA48CC4A1u, 0x1ED899B2u}, {0x6C0B85D0u, 0xD155F3DAu}})
    Change(ctx, effect, Values::Inside(set, part), seconds);
  if (const std::uint32_t sky = Values::Inside(set, kSkyOf)) {
    Values v(ctx);
    guest::Call(ctx, kChangeSky, {v.All(sky).at(), 0});
  }
  const std::uint32_t none = Values::Inside(Values::Global(kNothing), kBloomOf);
  if (more && none && !Effect(ctx, kMoreBloom)) {
    Values v(ctx);
    guest::Call(ctx, kAddEffect, {v.Number(kViewport, 0).Name(kName, kMoreBloom).All(none).at(), 0});
    g_added = true;
  }
  // Going out it stays on until it is through: switched off, it would be gone at once.
  if (Effect(ctx, kMoreBloom)) Change(ctx, kMoreBloom, more ? more : none, seconds, !more && seconds > 0);
  g_until = GetTickCount64() + static_cast<ULONGLONG>(seconds * 1000);
  ++g_changes;
}
// Called for as long as the title's own is right. No seconds: at once, also when it was on its way already.
void GiveBack(PPCContext& ctx, const Area* own, float seconds) {
  const bool first = std::exchange(g_set, false), more = own && own->more_bloom;
  if (!first && !g_ending) return;
  g_area = nullptr;
  g_ending = true;
  // The title may have chosen something else since, or cleared it all on the way to another level.
  if (AskedNow(ctx) != g_asked) g_until = 0;
  else if (first || (seconds <= 0 && GetTickCount64() < g_until)) {
    Put(ctx, Values::Global(kNow), more ? Values::Inside(Values::Global(own->effects), kMoreBloomOf) : 0, seconds);
    g_asked = AskedNow(ctx);
  }
  if (GetTickCount64() < g_until) return;
  g_ending = false;
  if (std::exchange(g_added, false) && !more && Effect(ctx, kMoreBloom)) {
    Values v(ctx);
    guest::Call(ctx, kRemoveEffect, {v.Number(kViewport, 0).Name(kName, kMoreBloom).at(), 0});
  }
}

// ---- the light on the skater and the board, for a drawn frame. The last of a list of sets counts, and the first is how it was made.
struct Lit {
  std::uint32_t at = 0, own = 0, put = 0;
};
std::vector<Lit> g_lit;
int g_settle = 0;  // drawn frames for which the light on them does not fade
bool Lights(std::uint32_t name, std::uint32_t set) {
  const std::uint32_t list = At(kLights), count = std::min(At(kLights + 4), 2000u);
  for (std::uint32_t i = 0; i < count; ++i)
    if (At(list + i * 8 + 4) == name) {
      const std::uint32_t of = At(At(At(list + i * 8) + 0x34) + 4);
      return of == set || of == kEverybody;
    }
  return false;
}
// The title fades from one set to the next in a quarter of a second of its own clock, which stands still with a paused take.
void Settle(std::uint32_t lit, std::uint32_t set) {
  const std::uint32_t fades = At(lit + 0x34), list = At(fades), count = std::min(At(fades + 4), 64u);  // {share, seconds, way, light}
  for (std::uint32_t i = 0; list && i < count; ++i) {
    const std::uint32_t one = list + i * 16;
    const float there[3] = {1, 0.25f, 0}, gone[3] = {0, -1, -1};  // the title takes the ones below zero off the list
    // One the title is letting go of is out of reach by now. It must leave: the title's list has room for 32 and never looks.
    float way = 0;
    guest::ReadFloat(one + 8, way);
    guest::WriteFloats(one, way >= 0 && Lights(At(one + 0xC), set) ? there : gone, 3);
  }
}
// Without a take they keep their own.
void People(PPCContext& ctx, bool take, std::uint32_t lights) {
  for (const std::uint32_t object : skater::Objects()) {
    const std::uint32_t model = guest::Call(ctx, game::kComponent, {object, game::kModelName}).r3, lit = At(At(model + 0x210) + 0x40);
    const std::uint32_t list = At(lit + 0xC), count = At(lit + 0x10);
    if (!model || !lit || !list || !count || count > 64) continue;
    Lit one{list + (count - 1) * 4};
    one.own = At(one.at), one.put = !take ? one.own : lights ? lights : At(list);
    if (one.own != one.put && guest::WriteU32(one.at, one.put)) g_lit.push_back(one);
    if (g_settle) Settle(lit, one.put);
  }
}
}  // namespace

void Frame(PPCContext& ctx, const Shown* shown) {
  // Back from a take, the fade of their light may be standing still.
  static bool take = false;
  if (std::exchange(take, shown && shown->take) && !take) g_settle = 4;
  if (!take && g_settle) --g_settle, People(ctx, false, 0);
  if (!shown && !g_set && !g_ending) return;
  const Light own_skater = Own(kSkater), own_camera = Own(kCamera);
  const Area* own = own_camera.picture ? own_camera.picture : own_skater.picture;
  if (!shown) return GiveBack(ctx, own, 0);
  const Light skater = shown->take ? Around(ctx, shown->skater, true) : own_skater, camera = Around(ctx, shown->camera, false);
  const Area* want = camera.picture ? camera.picture : skater.picture;
  const auto far_from = [](const Vec3& a, const Vec3& b) { return Dot(a - b, a - b) > 25; };
  const bool cut = !shown->moving || far_from(shown->camera, g_camera) || (shown->take && far_from(shown->skater, g_skater));
  g_camera = shown->camera, g_skater = shown->skater;
  if (take) {
    g_settle = cut ? 3 : std::max(0, g_settle - 1);  // what is new on the list only shows up with the frame after
    People(ctx, true, skater.people);
  }
  const float seconds = cut ? 0.f : (want && want->by_skater ? 0.25f : 1.f) * shown->stretch;
  const bool started = GetTickCount64() < g_until;
  if (want == own) return GiveBack(ctx, own, seconds);
  const bool new_area = !g_set || want != g_area;
  // The title may have changed its mind in between: its own skater left the garage, or its pause menu came and went.
  const bool other = !new_area && AskedNow(ctx) != g_asked;
  if (!new_area && !other && !(cut && started)) return;
  g_again += other;
  g_set = true, g_ending = false, g_area = want;
  const std::uint32_t set = Values::Global(want ? want->effects : kOutside);
  Put(ctx, set, want && want->more_bloom ? Values::Inside(set, kMoreBloomOf) : 0, new_area ? seconds : 0);
  g_asked = AskedNow(ctx);
}

void Fade(PPCContext& ctx, float seconds) {
  const std::uint32_t list = At(kLitObjects), count = At(kLitObjects + 4);
  for (std::uint32_t i = 0; i < count && i < 4096; ++i) guest::Call(ctx, kFade, {At(list + i * 8)}, seconds);
}

void PutBack() {
  for (const Lit& one : g_lit)
    if (At(one.at) == one.put) guest::WriteU32(one.at, one.own);
  g_lit.clear();
}

void Leave(PPCContext& ctx) {
  PutBack();
  Frame(ctx, nullptr);
}

std::string Describe() {
  char text[96];
  std::snprintf(text, sizeof text, "lighting set %d area %08X changes %d again %d lit %zu", g_set, g_area ? g_area->effects : 0, g_changes, g_again, g_lit.size());
  return text;
}
}  // namespace dolly::lighting
