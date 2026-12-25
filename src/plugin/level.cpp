#include "plugin/level.h"

#include <algorithm>
#include <cctype>
#include <initializer_list>

#include "core/roster.h"
#include "plugin/guest.h"

namespace dolly::level {
namespace {
// ---- the title's own functions
constexpr std::uint32_t kSession = 0x82731994, kGameMode = 0x827315D4, kZoneMaps = 0x82734380, kScripts = 0x82742C2C, kStartedAs = 0x82731CB8;
constexpr std::uint32_t kInFrontend = 0x821C6840, kChangePending = 0x822B4B68, kSkatersReady = 0x822A36D0, kDelayedBySystem = 0x822B16D0, kInNetGame = 0x822A2B28,
                        kInMultiplayer = 0x822A3320, kProfile = 0x8217C1D0, kProfileName = 0x821A2420, kElementExists = 0x82391948, kGlobalInteger = 0x82216E58, kCareerFlag = 0x822CD808;
constexpr std::uint32_t kAllocate = 0x82091068, kConstruct = 0x82211B90, kAddChecksum = 0x82214A50, kAddInteger = 0x82214920, kEmpty = 0x82213B18, kFree = 0x82091118;
constexpr std::uint32_t kScriptExists = 0x8220D7E0, kSpawnScript = 0x82210860, kKillScript = 0x822102C0;
// ---- its names, as checksums
constexpr std::uint32_t kLoadMainMenu = 0x99CE4D72, kLoadHouses = 0x16A10A9A, kSingleSession = 0x1CA38B5C, kZones = 0x7A354E97;
constexpr std::uint32_t kChangingLevels = 0xE997DB9F, kDeviceChecked = 0x89680626;
constexpr std::uint32_t kMenuWheel = 0x105A3241;
constexpr std::uint32_t kAttractTimer = 0x71AC14A6, kDestroyMenu = 0xCA5D3848, kFirstInput = 0x848B6AD1, kSetFreeSkate = 0xC6B0BD09, kLoadSkater = 0x960CADFC, kResetMode = 0xB25EC85B,
                        kChangeLevel = 0xAB391C55, kPutOnBoard = 0x0724F527;
constexpr std::uint32_t kNameOfSkater = 0xA1DC81F9;

std::uint32_t At(std::uint32_t address) {
  std::uint32_t v = 0;
  return address && guest::ReadU32(address, v) ? v : 0;
}

struct Part {
  const char* name;
  std::uint32_t load;  // "load_" and the name
};
constexpr Part kParts[] = {{"z_houses", kLoadHouses},     {"z_cretepark", 0x2843FDC8}, {"z_shops", 0x896A81B2},   {"z_center", 0xC3861475},  {"z_citypark", 0x6B210C50}, {"z_ghetto", 0x47595A1A},
                           {"z_funpark", 0x2349A9C0}, {"z_cartoon", 0x46DC9EA7},   {"z_factory", 0x35DBE6E9}, {"z_parking", 0x7CDAAA6A}, {"z_inschool", 0xF6283A48}, {"z_outschool", 0x6965FE62}};

std::string Plain(std::string name) {
  std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (name.size() > 4 && name.ends_with("_net")) name.resize(name.size() - 4);
  return std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; }) ? name : std::string{};
}
std::string Text(std::uint32_t address) {
  char text[33] = {};
  return address && guest::Read(address, text, 32) ? Plain(text) : std::string{};
}

// The city is one map whose parts come and go around the skater. This is what says which one he is in.
std::uint32_t City() {
  const std::uint32_t end = At(kZoneMaps);
  std::uint32_t node = At(end + 4);
  if (!end) return 0;
  for (int i = 0; i < 64 && node && node != end; ++i, node = At(node + 4))
    if (const std::uint32_t map = At(node); map && At(map) == kZones) return At(map + 0x90);
  return 0;
}

// Named values for a script. The title keeps them in blocks of its own.
class Values {
 public:
  explicit Values(PPCContext& ctx) : ctx_(ctx), at_(guest::Call(ctx, kAllocate, {8, 1}).r3) {
    if (at_) guest::Call(ctx_, kConstruct, {at_});
  }
  ~Values() {
    if (at_) guest::Call(ctx_, kEmpty, {at_}), guest::Call(ctx_, kFree, {at_});
  }
  Values(const Values&) = delete;
  Values& operator=(const Values&) = delete;
  Values& Name(std::uint32_t name, std::uint32_t value) {
    if (at_) guest::Call(ctx_, kAddChecksum, {at_, name, value});
    return *this;
  }
  Values& Flag(std::uint32_t flag) { return Name(0, flag); }
  Values& Number(std::uint32_t name, std::uint32_t value) {
    if (at_) guest::Call(ctx_, kAddInteger, {at_, name, value});
    return *this;
  }
  std::uint32_t at() const { return at_; }

 private:
  PPCContext& ctx_;
  std::uint32_t at_;
};

bool Is(PPCContext& ctx, std::uint32_t question) { return (guest::Call(ctx, question, {0, 0}).r3 & 0xFF) != 0; }
std::uint32_t Global(PPCContext& ctx, std::uint32_t name) { return guest::Call(ctx, kGlobalInteger, {name, 0}).r3; }
bool OnScreen(PPCContext& ctx, std::uint32_t element) {
  Values id(ctx);
  return id.Name(0x40C698AF, element).at() && (guest::Call(ctx, kElementExists, {id.at(), 0}).r3 & 0xFF) != 0;
}

// The title runs it with its next update.
bool Spawn(PPCContext& ctx, std::uint32_t script, const Values* values = nullptr) {
  if (!(guest::Call(ctx, kScriptExists, {script}).r3 & 0xFF)) return false;
  // Two more arguments lie on the stack, where guest::Call puts its frame.
  const std::uint32_t frame = (static_cast<std::uint32_t>(ctx.r1) - 0x100) & ~15u;
  guest::WriteU32(frame + 0x54, 0), guest::WriteU32(frame + 0x5C, 0);
  return guest::Call(ctx, kSpawnScript, {script, values ? values->at() : 0, 0, 0, 0, 0, 0, 0}).r3 != 0;
}
bool Running(std::uint32_t script) {
  std::uint32_t s = At(kScripts);
  for (int i = 0; s && i < 4096; ++i, s = At(s + 4)) {
    if (!(At(s + 0xDC) >> 24 & 0x80) || !At(s + 0x10)) continue;
    if (At(s + 0xD8) == script) return true;
    // It may be waiting for another script that it called.
    const std::uint32_t calls = At(s + 0xA4), depth = std::min(At(s + 0x38), 64u);
    for (std::uint32_t k = 0; calls && k < depth; ++k)
      if (At(calls + k * 0x34) == script) return true;
  }
  return false;
}

// Why now is a bad moment, or nothing.
std::string Busy(PPCContext& ctx) {
  const std::uint32_t session = At(kSession);
  if (!session || !At(session + 0x20) || !At(0x82731548) || !At(0x82778B50) || !At(kGameMode)) return "The game is still starting.";
  for (const std::uint32_t name : {kChangingLevels, 0xA8E4D41Bu, 0x39899380u, 0x75CB7691u, 0x5E49CB52u, 0x93E45C09u, 0x81927CEFu, 0x2BA74930u})
    if (Global(ctx, name)) return "The game is busy. Try again in a moment.";
  if (Is(ctx, kChangePending) || Is(ctx, kDelayedBySystem)) return "The game is busy. Try again in a moment.";
  if (Is(ctx, kInNetGame) || Is(ctx, kInMultiplayer)) return "Dolly works in single player only.";
  for (const std::uint32_t box : {0x3B56E746u, 0x8042439Du, 0x2EDB780Fu, 0xE8E406BCu, 0x4C8BF619u, 0x31631B98u})
    if (OnScreen(ctx, box)) return "Answer the game's own message first.";
  return {};
}

// ---- on the way. Each step starts one of the game's scripts and waits until it has ended.
enum Stop { kNowhere, kCloseMenu, kBindPad, kMode, kSkater, kReset, kLoad, kArrive };
struct {
  Stop at = kNowhere;
  bool started = false;
  std::uint32_t load = 0;
  int who = 0;
  std::string name;
  float waited = 0, whole = 0, there = 0;
  int idle = 0;  // drawn frames since the script was gone
} g_way;

int g_swap = 0;   // drawn frames left to wait for the script that puts somebody else on the board
int g_next = -1;  // who was chosen. The game is busy for a few seconds after each change
float g_next_for = 0;  // seconds he has been waiting

void Next(Stop stop) { g_way.at = stop, g_way.started = false, g_way.waited = 0, g_way.idle = 0; }
}  // namespace

bool InMenu(PPCContext& ctx) {
  const std::uint32_t career = At(At(kSession) + 0x20);
  return career && At(kSession) && At(career + 0xA8) && (guest::Call(ctx, kInFrontend, {}).r3 & 0xFF) != 0;
}

std::string Here() {
  const std::uint32_t slot = City(), now = At(slot + 4);
  if (const std::string name = slot && now ? Text(now + 0x78) : std::string{}; !name.empty()) return name;
  return Text(kStartedAs);
}

bool Going() { return g_way.at != kNowhere; }

int Who(PPCContext& ctx) {
  if (!At(kSession) || !At(0x827319DC)) return -1;
  const std::uint32_t profile = guest::Call(ctx, kProfile, {At(kSession), 0}).r3;
  return profile ? SkaterByKey(guest::Call(ctx, kProfileName, {profile}).r3) : -1;
}

bool FreeSkate() { return At(At(kGameMode) + 0xC) == kSingleSession; }

bool Unlocked(PPCContext& ctx, int who) {
  if (who < 0 || who >= kSkaterCount) return false;
  if (!kSkaters[who].lock) return true;
  const std::uint32_t career = At(At(At(kSession) + 0x20) + 4);
  return career && (guest::Call(ctx, kCareerFlag, {career, static_cast<std::uint32_t>(kSkaters[who].lock)}).r3 & 0xFF) != 0;
}

bool Swap(PPCContext& ctx, int who, std::string& problem) {
  if (Going()) return problem = "The game is busy. Try again in a moment.", false;
  if (InMenu(ctx) || !Is(ctx, kSkatersReady)) return problem = "There is no skater to change yet.", false;
  if (!FreeSkate()) return problem = "The career is for your own skater. In Free Skate it can be anybody.", false;
  if (!Unlocked(ctx, who)) return problem = "This skater is not unlocked yet.", false;
  g_next = who, g_next_for = 0;
  return true;
}
bool Changing() { return g_swap > 0 || g_next >= 0; }
bool Swapping(bool& last) { return last = g_swap == 1, g_swap > 0; }

bool Go(PPCContext& ctx, const std::string& place, int who, std::string& problem, bool only_ask) {
  if (Going()) return problem = "Dolly is on its way already.", false;
  const std::string name = place.empty() ? "z_houses" : Plain(place);
  const Part* part = std::find_if(std::begin(kParts), std::end(kParts), [&](const Part& p) { return name == p.name; });
  if (part == std::end(kParts)) return problem = "Dolly does not know the way to where this take was recorded.", false;
  if (problem = Busy(ctx); !problem.empty()) return false;
  if (!InMenu(ctx) || At(At(kSession) + 0x9C) != kLoadMainMenu || !OnScreen(ctx, kMenuWheel)) return problem = "Go back to the game's main menu first.", false;
  if (only_ask) return true;
  g_way = {};
  g_way.load = part->load;
  g_way.name = part->name;
  g_way.who = Unlocked(ctx, who) ? who : 0;
  Next(kCloseMenu);
  return true;
}

namespace {
void NextSkater(PPCContext& ctx, float seconds, std::string& problem) {
  if (InMenu(ctx) || !FreeSkate() || Who(ctx) == g_next) return void(g_next = -1);
  if (const std::string busy = Busy(ctx); !busy.empty()) {
    if ((g_next_for += std::min(seconds, 0.25f)) > 15) problem = busy, g_next = -1;
    return;
  }
  Values v(ctx);
  if (Spawn(ctx, kPutOnBoard, &v.Name(kNameOfSkater, kSkaters[g_next].key))) g_swap = 4;
  else problem = "The game would not change the skater.";
  g_next = -1;
}
}  // namespace

Trip Step(PPCContext& ctx, float seconds, std::string& problem) {
  if (g_swap) g_swap = Running(kPutOnBoard) ? 4 : g_swap - 1;
  else if (g_next >= 0) NextSkater(ctx, seconds, problem);
  if (!Going()) return Trip::None;
  // A frame that took long was the game loading, not waiting.
  g_way.waited += std::min(seconds, 0.25f);
  g_way.whole += std::min(seconds, 0.25f);
  const auto fail = [&](const char* why) {
    problem = why;
    g_way.at = kNowhere;
    return Trip::Failed;
  };
  // Starts the script of this step, then says when it is over.
  const auto over = [&](std::uint32_t script, const auto& start) {
    if (!g_way.started) {
      g_way.started = true;
      if (!start()) g_way.waited = 1e6f;
      return false;
    }
    g_way.idle = Running(script) ? 0 : g_way.idle + 1;
    return g_way.idle >= 3;
  };
  switch (g_way.at) {
    case kCloseMenu:
      if (over(kDestroyMenu, [&] { return guest::Call(ctx, kKillScript, {kAttractTimer}), Spawn(ctx, kDestroyMenu); }) && !OnScreen(ctx, kMenuWheel)) Next(kBindPad);
      break;
    case kBindPad:
      // Nobody has touched the menu yet, so the game does not know whose controller it is.
      if (!g_way.started && Global(ctx, kDeviceChecked) != 0xFFFFFFFF) Next(kMode);
      else if (over(kFirstInput, [&] {
                 Values v(ctx);
                 return Spawn(ctx, kFirstInput, &v.Number(0xC9428A08, 0).Flag(0xBF5CAB97));
               }))
        Next(kMode);
      break;
    case kMode:
      if (over(kSetFreeSkate, [&] { return Spawn(ctx, kSetFreeSkate); }) && At(At(kGameMode) + 0xC) == kSingleSession) Next(kSkater);
      break;
    case kSkater:
      if (over(kLoadSkater, [&] {
            Values v(ctx);
            return Spawn(ctx, kLoadSkater, &v.Name(kNameOfSkater, kSkaters[g_way.who].key).Flag(0x2A7BD769));
          }) && !Global(ctx, kChangingLevels))
        Next(kReset);
      break;
    case kReset:
      // As the menu does, and only when no career is in memory: it would be cleared.
      if (!g_way.started && guest::Call(ctx, kCareerFlag, {At(At(At(kSession) + 0x20) + 4), 115}).r3) Next(kLoad);
      else if (over(kResetMode, [&] { return Spawn(ctx, kResetMode); })) Next(kLoad);
      break;
    case kLoad:
      if (!g_way.started) {
        g_way.started = true;
        Values v(ctx);
        if (!Spawn(ctx, kChangeLevel, &v.Name(0x651533EC, g_way.load).Flag(0x856E853E))) return fail("The game would not start the level.");
      } else if (Global(ctx, kChangingLevels) || !InMenu(ctx)) Next(kArrive);
      break;
    case kArrive: {
      const std::uint32_t slot = City();
      const bool here = !Global(ctx, kChangingLevels) && !Is(ctx, kChangePending) && !InMenu(ctx) && At(At(kSession) + 0x9C) == g_way.load && Is(ctx, kSkatersReady) && slot && !At(slot) && At(slot + 4);
      g_way.there = here ? g_way.there + std::min(seconds, 0.05f) : 0;
      if (g_way.there > 1.5f) return g_way.at = kNowhere, Trip::There;
      break;
    }
    case kNowhere: break;
  }
  // Loading goes on for a while; every other step takes a moment.
  if (g_way.waited > (g_way.at == kArrive ? 90.f : g_way.at == kSkater ? 45.f : 10.f)) return fail("The level did not come up. Go there yourself, then press [@play].");
  return Trip::Going;
}
}  // namespace dolly::level
