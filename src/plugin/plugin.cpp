// Dolly's in-game half: attaches to the title, hooks one drawn frame, and answers commands.
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <map>
#include <mutex>
#include <sstream>
#include <vector>

#include "core/build_check.h"
#include "core/history.h"
#include "core/roster.h"
#include "kinhook/kinhook.hpp"
#include "plugin/camera.h"
#include "plugin/director.h"
#include "plugin/effects.h"
#include "plugin/exporter.h"
#include "plugin/guest.h"
#include "plugin/input.h"
#include "plugin/level.h"
#include "plugin/lighting.h"
#include "plugin/looks.h"
#include "plugin/overlay.h"
#include "plugin/pipe.h"
#include "plugin/quality.h"
#include "plugin/skater.h"
#include "plugin/window.h"
#include "ui/art.h"
#include "ui/keys.h"
#include "ui/menu.h"

namespace {
namespace guest = dolly::guest;
namespace level = dolly::level;
namespace lighting = dolly::lighting;
namespace camera = dolly::camera;
namespace input = dolly::input;
namespace overlay = dolly::overlay;
namespace ui = dolly::ui;
namespace window = dolly::window;
namespace director = dolly::director;
namespace looks = dolly::looks;
namespace exporter = dolly::exporter;
namespace quality = dolly::quality;

constexpr std::uint32_t kDrawFrame = 0x822FA7F8;  // particles, world, then the 2D layer
constexpr std::uint32_t kDrawHud = 0x822FFAB8;
constexpr std::uint32_t kSetSpeed = 0x8222A818;  // keeps it in kSpeed
constexpr std::uint32_t kSpeed = 0x826E0A24;
constexpr std::uint32_t kRunTasks = 0x821F0860, kFirstTasks = 0x8222A9E0;  // the title's own lists of work, and where the first of a frame returns to
constexpr std::uint32_t kFrameSeconds = 0x826E6B98;  // how far the title's clock moves this frame

std::FILE* g_log = nullptr;
void Log(const char* format, ...) {
  if (!g_log) return;
  va_list args;
  va_start(args, format);
  std::vfprintf(g_log, format, args);
  va_end(args);
  std::fputc('\n', g_log);
  std::fflush(g_log);
}

std::string Format(const char* format, ...) {
  char text[1024];
  va_list args;
  va_start(args, format);
  std::vsnprintf(text, sizeof text, format, args);
  va_end(args);
  return text;
}

// ---- work handed from the command pipe to the title's thread
struct Job {
  std::function<std::string(PPCContext&)> run;
  std::string reply;
  bool done = false, dropped = false;
};
std::mutex g_jobs_lock;
std::condition_variable g_jobs_done;
std::deque<std::shared_ptr<Job>> g_jobs;

std::string OnTitleThread(std::function<std::string(PPCContext&)> run) {
  auto job = std::make_shared<Job>();
  job->run = std::move(run);
  std::unique_lock lock(g_jobs_lock);
  g_jobs.push_back(job);
  if (!g_jobs_done.wait_for(lock, std::chrono::seconds(3), [&] { return job->done; })) {
    job->dropped = true;
    return "error: the game is not drawing frames";
  }
  return job->reply;
}

void RunJobs(PPCContext& ctx) {
  std::deque<std::shared_ptr<Job>> jobs;
  {
    std::lock_guard lock(g_jobs_lock);
    jobs.swap(g_jobs);
  }
  for (auto& job : jobs) {
    if (job->dropped) continue;
    std::string reply = job->run(ctx);
    std::lock_guard lock(g_jobs_lock);
    job->reply = std::move(reply);
    job->done = true;
  }
  if (!jobs.empty()) g_jobs_done.notify_all();
}

HANDLE g_leave = nullptr;

// ---- state used only on the title's thread
kinhook::hooks::InlineHook g_draw_hook, g_hud_hook, g_clock_hook;
bool g_hide_hud = false, g_frozen = false;
float g_speed = 1, g_fly_speed = 6;
bool g_menu = false;
bool g_lobby = false;    // the game is in its own main menu
int g_with = -1;          // who takes are opened with from there; -1 for whoever skated them
struct Roster {           // looked up now and then, while the menu is up
  int who = -1, wait = 0;
  std::uint64_t locked = 0;
} g_roster;
std::atomic<bool> g_adding{false};  // the window that asks for files is open, on a thread of its own
bool g_flying = false;   // with the menu up, the mouse turns the camera instead of moving the pointer
bool g_clean = false;    // nothing is drawn on the picture
bool g_turning = false;  // the right mouse button is held in the picture
camera::Shot g_own;      // where the free camera was left when the picture went to the path
bool g_has_own = false;
struct Before {          // what the cinematic or the export interrupted
  bool on = false, menu = false, flying = false, clean = false, free = false, playing = false, use_path = true;
  camera::Shot shot;
} g_before;
dolly::History<dolly::Look> g_history;
LARGE_INTEGER g_last_time{}, g_frequency{};
std::uint64_t g_frames = 0;
#ifdef DOLLY_DEV
std::atomic<bool> g_drawing{false};
#endif

// How fast the world goes: with the take, so that water and smoke stop and slow down when it does.
float WorldSpeed() {
  if (g_frozen) return 0;
  const director::Status d = director::Get();
  return !d.playing || exporter::Now().running ? g_speed : d.paused ? 0 : g_speed * std::min(std::fabs(d.rate), 4.f);
}
float g_applied = 1;
void ApplySpeed(PPCContext& ctx) { guest::Call(ctx, kSetSpeed, {}, g_applied = WorldSpeed()); }
void SetFree(PPCContext& ctx, bool on) {
  camera::SetFree(on);
  if (!on && g_frozen) {
    g_frozen = false;
    ApplySpeed(ctx);
  }
}

std::string Execute(PPCContext& ctx, const std::string& line);
void Lobby(PPCContext& ctx);
void Travel(PPCContext& ctx, float seconds);
void Everybody(PPCContext& ctx);
void Hide() {
  g_menu = g_flying = g_turning = false;
  ui::Closed();
}
// Opening goes straight into the free camera, and closing gives the title its own camera back.
void SetMenu(PPCContext& ctx, bool on) {
  if (!on && g_menu) Hide();
  if (!on && director::Get().playing) Execute(ctx, "play 0");
  g_menu = on;
  g_flying = false;
  if (on && window::PointerLocked()) ui::Say("The game holds the mouse. Start it without its own mouse control to use the menu.");
  g_clean = g_turning = g_has_own = false;
  SetFree(ctx, on && !g_lobby);
}
// Opened over the cinematic, the menu stays with the moment on screen.
void StayHere(PPCContext& ctx) {
  std::string reply;
  g_before.on = false;
  director::Command(ctx, "pause 1", reply);
  director::Command(ctx, Format("seek %.6f", director::Get().clock), reply);
}
void SetHidden(PPCContext& ctx, bool on) {
  if (on == g_clean || (!on && !camera::Free() && !director::Get().playing)) return;
  if (!on && g_before.on) StayHere(ctx);
  if (on) Hide();
  else g_menu = true, g_flying = false;
  g_clean = on;
  if (on && !camera::Free() && !director::Get().playing) SetFree(ctx, true);
}
// The free camera is found again where it was left.
void SetView(PPCContext& ctx, bool own) {
  if (own == camera::Free()) return;
  if (!own) g_own = camera::Current(), g_has_own = true, camera::SetFree(false);
  else if (SetFree(ctx, true); g_has_own) camera::Place(g_own);
}

bool Showing() { return director::Get().cinematic || exporter::Now().running; }
std::string StartShow(PPCContext& ctx, const std::string& line) {
  const Before before{true, g_menu, g_flying, g_clean, camera::Free(), director::Get().playing, director::Get().use_path, camera::Current()};
  std::string reply;
  if (!exporter::Command(ctx, line, reply)) director::Command(ctx, line, reply);
  if (!Showing()) return reply;
  g_before = before;
  if (g_menu) Hide();
  if (!exporter::Single()) camera::SetFree(false);
  g_clean = true;
  return reply;
}
// Everything as it was, with the take waiting where the cinematic got to. From plain skating there is nothing to wait for.
void EndShow(PPCContext& ctx) {
  g_before.on = false;
  if (!g_before.menu && !g_before.free && !g_before.playing) Execute(ctx, "play 0");
  g_menu = g_before.menu;
  g_flying = g_before.flying;
  g_clean = g_before.clean;
  if (!g_before.use_path) Execute(ctx, "usepath 0");
  // They may have looked around or frozen the game meanwhile, and with Dolly closed nothing would show it.
  if (g_before.free) SetFree(ctx, true), camera::Place(g_before.shot);
  else if (g_menu || director::Get().playing) camera::SetFree(false);
  else SetFree(ctx, false);
}

ui::Stage StageNow(PPCContext& ctx) {
  ui::Stage s;
  s.open = g_menu;
  s.frozen = g_frozen;
  s.hud = !g_hide_hud;
  s.flying = g_menu && g_flying && camera::Free();
  s.looking = g_turning;
  s.clean = g_clean;
  s.lobby = g_lobby;
  s.skater = g_lobby ? g_with : g_roster.who;
  s.locked = g_roster.locked;
  s.swap = !g_lobby && level::FreeSkate();
  s.speed = g_speed;
  s.fly_speed = g_fly_speed;
  s.run = [&ctx](const std::string& line) { return Execute(ctx, line); };
  return s;
}

// Which keys work with Dolly closed.
void TellHotkeys() {
  static unsigned known = 0;
  if (known == ui::Map().revision()) return;
  known = ui::Map().revision();
  std::uint8_t keys[256] = {};
  for (const dolly::KeyBinding& b : ui::Map().bindings())
    for (const dolly::Chord& c : b.chords)
      if (b.always && c.key) keys[c.key & 255] |= static_cast<std::uint8_t>(1 << ((c.ctrl ? 1 : 0) + (c.shift ? 2 : 0) + (c.alt ? 4 : 0)));
  window::SetHotkeys(keys);
}

// The keyboard and mouse, once a frame. The controller stays with the skater.
void Controls(PPCContext& ctx, const window::Input& in, const overlay::Focus& focus, float seconds) {
  camera::Flight fly;
  // The pointer is there to be used, and goes away only while the mouse turns the camera: with the right button held, or for
  // as long as they choose. The keys move the camera either way.
  const auto looking = [] { return camera::Free() && (g_turning || (g_menu && g_flying)); };
  const auto flying = [&] { return camera::Free() && (!g_menu || looking()); };
  for (const window::Event& e : in.events) {
    const bool working = g_menu || g_clean || camera::Free() || director::Get().playing;
    if (e.type == window::Event::kButton && e.code == 1) {
      g_turning = e.down && (g_menu ? !looking() && !focus.mouse : camera::Free());
      if (g_turning) g_flying = false;
      if (g_lobby) g_turning = false;
      if (g_turning && !camera::Free()) SetFree(ctx, true);
    }
    // A click means they want the pointer.
    if (e.type == window::Event::kButton && e.code == 0 && e.down && g_menu && camera::Free()) g_flying = false;
    if (e.type == window::Event::kBlur) g_turning = false;
    if (e.type == window::Event::kWheel && !focus.mouse) fly.zoom += e.y;
    const bool button = e.type == window::Event::kButton && e.code >= 2;
    if ((e.type != window::Event::kKey && !button) || !e.down) continue;
    const dolly::Chord pressed{static_cast<int>(button ? e.code + VK_MBUTTON - 2 : e.code), e.ctrl, e.shift, e.alt};
    // Whatever is pressed while filming, only stopping makes sense.
    if (exporter::Now().running) {
      const dolly::KeyBinding* b = ui::Map().Press(pressed, false);
      if (!e.repeat && (pressed.key == VK_ESCAPE || (b && (b->always || std::string_view(b->id) == "play")))) Execute(ctx, "export stop");
      continue;
    }
    if (ui::Listening()) {
      if (!e.repeat) ui::Hear(pressed);
      continue;
    }
    if (focus.typing && (pressed.key == VK_ESCAPE || dolly::FieldKeeps(pressed))) continue;
    if (button && focus.mouse) continue;
    if (e.code == VK_ESCAPE && !e.repeat && working) {
      if (director::Get().cinematic) Execute(ctx, "cinematic");
      else if (g_menu) SetMenu(ctx, false);
      else if (g_clean) SetHidden(ctx, false);
      else if (director::Get().playing) Execute(ctx, "play 0");
      continue;
    }
    if (const dolly::KeyBinding* b = ui::Map().Press(pressed, flying()); b && (working || b->always)) ui::Do(StageNow(ctx), b->id, e.repeat);
  }
  if (g_before.on && !Showing()) EndShow(ctx);
  if (!camera::Free()) g_turning = false;
  if (g_clean && !camera::Free() && !director::Get().playing) g_clean = false, SetFree(ctx, false);  // back to plain skating
  if (camera::Free() && !focus.typing && !ui::Listening()) {
    const bool all = flying();
    const dolly::Keymap& keys = ui::Map();
    const auto axis = [&](const char* plus, const char* minus) { return (keys.Held(plus, in.held, all) ? 1.f : 0.f) - (keys.Held(minus, in.held, all) ? 1.f : 0.f); };
    fly.move = {axis("fly-right", "fly-left"), axis("fly-up", "fly-down"), axis("fly-forward", "fly-back")};
    fly.roll = axis("roll-right", "roll-left");
    fly.speed = g_fly_speed * (keys.Held("fly-fast", in.held) ? 4.f : 1.f) * (keys.Held("fly-slow", in.held) ? 0.25f : 1.f);
  }
  fly.look_x = in.look_x;
  fly.look_y = in.look_y;
  if (exporter::Now().running) fly = {}, g_turning = false;  // the camera holds still for the picture
  camera::Fly(fly, seconds);
  TellHotkeys();
  window::Set({g_menu, looking(), g_menu || g_clean || camera::Free() || director::Get().playing});
}

#ifdef DOLLY_DEV
// "movers! <seconds> <file>": every object that has a model and changed since the frame before.
std::FILE* g_movers = nullptr;
float g_movers_left = 0;
void Movers(PPCContext& ctx, float seconds) {
  if (!g_movers) return;
  struct Last { std::uint32_t flags, name; float at[3], shown[3]; std::uint64_t seen; };
  static std::map<std::uint32_t, Last> last;
  std::uint32_t manager = 0;
  guest::ReadU32(0x82750260, manager);
  std::fprintf(g_movers, "F %llu %.5f\n", g_frames, seconds);
  for (std::uint32_t c = guest::Call(ctx, 0x82223668, {manager, 0x286A8D26}).r3, i = 0; c && i < 6000; ++i, guest::ReadU32(c + 0x14, c)) {
    std::uint32_t object = 0, type = 0, skeleton = 0, bones = 0, drawn = 0;
    Last now{};
    if (!guest::ReadU32(c + 0xC, object)) break;
    guest::ReadU32(object + 0x134, now.flags), guest::ReadU32(object + 0x28, now.name), guest::ReadFloats(object + 0x70, now.at, 3), guest::ReadFloats(c + 0x260 + 48, now.shown, 3);
    now.seen = g_frames;
    const auto [it, fresh] = last.try_emplace(object, now);
    if (fresh || it->second.name != now.name) {
      guest::ReadU32(object + 0x1C, type), guest::ReadU32(c + 0x210, drawn);
      if (const std::uint32_t s = guest::Call(ctx, 0x8221DB50, {object, 0x222756D5}).r3) guest::ReadU32(s + 0x18, skeleton), guest::ReadU32(skeleton + 0x220, bones);
      const bool person = guest::Call(ctx, 0x8221DB50, {object, 0xD9746362}).r3 != 0, car = guest::Call(ctx, 0x8221DB50, {object, 0xE47F1B79}).r3 != 0;
      std::fprintf(g_movers, "N %08X type %08X name %08X bones %u model %08X person %d car %d\n", object, type, now.name, bones, drawn, person, car);
    }
    if (fresh || it->second.flags != now.flags || std::memcmp(it->second.at, now.at, 24))
      std::fprintf(g_movers, "M %08X %X %.3f %.3f %.3f %.3f %.3f %.3f\n", object, now.flags, now.at[0], now.at[1], now.at[2], now.shown[0], now.shown[1], now.shown[2]);
    it->second = now;
  }
  std::erase_if(last, [&](const auto& o) { return o.second.seen != g_frames && (std::fprintf(g_movers, "D %08X\n", o.first), true); });
  if ((g_movers_left -= seconds) > 0) return;
  std::fclose(g_movers);
  g_movers = nullptr;
  last.clear();
}
#endif

// By where the skater and the camera are that you see.
void Light(PPCContext& ctx, bool world, float game_seconds) {
  const director::Status now = director::Get();
  lighting::Shown shown{now.playing, {}, camera::Current().position, game_seconds > 0 && !(now.playing && now.paused)};
  // The take is paused for as long as it is filmed, and moved on by hand.
  if (exporter::Now().running) shown.moving = exporter::Moving(), shown.stretch = exporter::Stretch();
  const bool ours = world && (camera::Free() || now.playing) && (!now.playing || director::SkaterAt(ctx, shown.skater));
  lighting::Frame(ctx, ours ? &shown : nullptr);
}

void DrawFrame(PPCContext& ctx, std::uint8_t* base) {
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  const float seconds = g_last_time.QuadPart ? static_cast<float>(now.QuadPart - g_last_time.QuadPart) / g_frequency.QuadPart : 0.f;
  g_last_time = now;
  ++g_frames;
  director::PutBack(ctx), lighting::PutBack();  // in case the title drew twice without moving on
  RunJobs(ctx);
  Lobby(ctx);
  Everybody(ctx);
  const window::Input in = window::Take();
  const bool signs = ui::HasSigns() || exporter::Now().running;
  const overlay::Focus focus = overlay::Frame(in, seconds, g_menu || signs, [&](float scale) { ui::Draw(StageNow(ctx), scale); });
  Controls(ctx, in, focus, seconds);
  ui::Frame(StageNow(ctx));
  g_history.Watch(looks::Get(), director::Get().path->steps(), focus.held);
  input::KeepFromGame(director::WantsPad() || level::Going());
  camera::Shot title;
  float game_seconds = 0;
  guest::ReadFloat(kFrameSeconds, game_seconds);
  const bool world = camera::Observe(title);
  exporter::Frame(ctx);
  Travel(ctx, seconds);
#ifdef DOLLY_DEV
  Movers(ctx, seconds);
#endif
  if (world) director::BeforeDraw(ctx, title, game_seconds, seconds);
  else director::Watch();
  Light(ctx, world, game_seconds);
  // Whenever the title sets its skater up, it goes back to full speed by itself. Its own slow motion is left alone.
  float real = g_applied;
  guest::ReadFloat(kSpeed, real);
  if (WorldSpeed() != g_applied || (real == 1 && g_applied != 1)) ApplySpeed(ctx);
  int width = 0, height = 0;
  overlay::Size(width, height);
  looks::SetShape(width, height);
  static double clock = 0;
  looks::Frame(ctx, director::Get().playing ? director::Get().clock : clock += seconds, world);
  quality::Frame(width, height);
#ifdef DOLLY_DEV
  g_drawing = true;
#endif
  g_draw_hook.Original<guest::Func>()(ctx, base);
#ifdef DOLLY_DEV
  g_drawing = false;
#endif
  if (world) director::AfterDraw(ctx);
}

// The title has just set its clock, and nothing has moved yet.
void RunTasks(PPCContext& ctx, std::uint8_t* base) {
  if (static_cast<std::uint32_t>(ctx.lr) == kFirstTasks) {
    director::PutBack(ctx), lighting::PutBack();
    if (float seconds = 0; exporter::Step(WorldSpeed(), seconds)) guest::WriteFloat(kFrameSeconds, seconds);
  }
  g_clock_hook.Original<guest::Func>()(ctx, base);
}

// The numbers do not belong on film.
void DrawHud(PPCContext& ctx, std::uint8_t* base) {
  if (!g_hide_hud && !g_before.on && !exporter::Framing()) return g_hud_hook.Original<guest::Func>()(ctx, base);
  float seconds = 0;
  guest::ReadFloat(kFrameSeconds, seconds);
  lighting::Fade(ctx, seconds);
}

std::string Describe(PPCContext&) {
  const camera::Shot s = camera::Current();
  return Format("frame %llu free %d frozen %d hud %d speed %.3f pos %.3f %.3f %.3f ang %.5f %.5f %.5f fov %.3f", g_frames, camera::Free(), g_frozen, !g_hide_hud,
                g_speed, s.position.x, s.position.y, s.position.z, s.angles.yaw, s.angles.pitch, s.angles.roll, s.fov) + "\n" + director::Describe() + "\n" + lighting::Describe();
}

#ifdef DOLLY_DEV
// "trace <function> <calls>": who calls a title function, and with what.
struct Trace {
  kinhook::hooks::InlineHook hook;
  std::uint32_t function = 0, match = 0;
  std::atomic<int> left{0};
};
Trace g_traces[6];
template <int N>
void Traced(PPCContext& ctx, std::uint8_t* base) {
  Trace& t = g_traces[N];
  if ((!t.match || static_cast<std::uint32_t>(ctx.r3) == t.match) && t.left.fetch_sub(1) > 0)
    Log("trace %08X frame %llu %s thread %lu lr %08X r3 %08X r4 %08X r5 %08X r6 %08X r7 %08X r8 %08X f1 %g", t.function, g_frames, g_drawing ? "drawing" : "updating",
        GetCurrentThreadId(), static_cast<std::uint32_t>(ctx.lr), static_cast<std::uint32_t>(ctx.r3), static_cast<std::uint32_t>(ctx.Gpr(4)),
        static_cast<std::uint32_t>(ctx.Gpr(5)), static_cast<std::uint32_t>(ctx.Gpr(6)), static_cast<std::uint32_t>(ctx.Gpr(7)), static_cast<std::uint32_t>(ctx.Gpr(8)), ctx.f[1]);
  t.hook.Original<guest::Func>()(ctx, base);
}
kinhook::hooks::InlineHook g_skip;
void Skipped(PPCContext&, std::uint8_t*) {}
constexpr guest::Func kTraced[6] = {Traced<0>, Traced<1>, Traced<2>, Traced<3>, Traced<4>, Traced<5>};
bool Hook(kinhook::hooks::InlineHook& hook, const char* name, std::uint32_t function, guest::Func detour);
std::string StartTrace(std::uint32_t function, int calls, std::uint32_t match) {
  for (int i = 0; i < 6; ++i) {
    Trace& t = g_traces[i];
    if (t.function && t.function != function) continue;
    t.match = match;
    if (!t.function) {
      t.function = function;
      if (!Hook(t.hook, "trace", function, kTraced[i])) return "error: no hook";
    }
    t.left = calls;
    return "ok";
  }
  return "error: all traces are in use";
}
#endif

// The camera path and the look share one row of steps.
std::string StepBack(PPCContext& ctx, bool back) {
  if (director::Get().recording) return "error: Stop recording first.";
  g_history.Watch(looks::Get(), director::Get().path->steps(), false);
  const auto path = [&] {
    std::string reply;
    return director::Command(ctx, back ? "path undo" : "path redo", reply) && reply.rfind("error: ", 0) != 0;
  };
  dolly::Look look = looks::Get();
  const dolly::Step step = back ? g_history.Undo(look, path) : g_history.Redo(look, path);
  if (step == dolly::Step::None) return back ? "error: There is nothing to undo." : "error: There is nothing to redo.";
  const char* what = step == dolly::Step::Path ? "camera path" : look.world == looks::Get().world ? "look" : "world";
  const bool whole = step != dolly::Step::Look || looks::Put(look);
  g_history.Settle(looks::Get());
  return std::string(back ? "note: Undone: " : "note: Done again: ") + what + (whole ? "." : ", without its colour table, which could not be read.");
}

// ---- between the game's main menu and its levels
// Leaving a level by the game's own menu leaves nothing to film, and nobody to play the take with.
void Lobby(PPCContext& ctx) {
  const bool now = level::InMenu(ctx);
  if (now == std::exchange(g_lobby, now)) return;
  if (!now) return;
  if (exporter::Now().running) Execute(ctx, "export stop");
  g_before.on = false;
  director::Stop();
  g_clean = g_flying = g_turning = g_has_own = false;
  SetFree(ctx, false);
}

void Everybody(PPCContext& ctx) {
  if (!g_menu || --g_roster.wait > 0) return;
  g_roster.wait = 20;
  g_roster.who = g_lobby ? -1 : level::Who(ctx);
  g_roster.locked = 0;
  for (int i = 0; i < dolly::kSkaterCount; ++i)
    if (!level::Unlocked(ctx, i)) g_roster.locked |= 1ull << i;
}

std::filesystem::path WithFile() {
  const std::filesystem::path folder = director::Folder();
  return folder.empty() ? folder : folder / "skater.txt";
}
std::string SetSkater(PPCContext& ctx, const std::string& id) {
  const int who = dolly::SkaterById(id);
  if (who < 0 && id != "any") return "error: There is no such skater.";
  if (g_lobby) {
    if (who >= 0 && !level::Unlocked(ctx, who)) return "error: This skater is not unlocked yet.";
    g_with = who;
    const auto file = WithFile();
    std::error_code ignored;
    if (!file.empty()) std::filesystem::create_directories(file.parent_path(), ignored), director::WriteFile(file, id);
    return Describe(ctx);
  }
  if (who < 0) return "error: Say who.";
  if (director::Get().recording) return "error: Stop recording first.";
  if (Showing()) return "error: Stop the film first.";
  std::string problem;
  // With nothing playing, whoever was there before may be long gone.
  if (!director::Get().playing && !dolly::skater::Find(ctx, problem)) return "error: " + problem;
  if (dolly::skater::Falling()) return "error: The skater is off the board. Close Dolly, get back on it, then try again.";
  if (!level::Swap(ctx, who, problem)) return "error: " + problem;
  g_roster.who = who, g_roster.wait = 240;
  return Describe(ctx);
}

std::string Go(PPCContext& ctx, const std::string& take) {
  std::string reply, problem;
  const dolly::Take::Label about = director::About(take);
  const std::string& place = about.place;
  const int asked = g_with >= 0 ? g_with : dolly::SkaterByKey(about.skater), who = level::Unlocked(ctx, asked) ? asked : 0;
  // The take on screen stays when there is no way to go.
  if (!level::Go(ctx, place, who, problem, true)) return "error: " + problem;
  if (director::Get().playing) director::Command(ctx, "play 0", reply);
  if (!director::Command(ctx, "take load " + take, reply) || reply.rfind("error: ", 0) == 0) return reply;
  if (!level::Go(ctx, place, who, problem)) return "error: " + problem;
  Hide();
  SetFree(ctx, false);
  return "note: " + (place.empty() ? std::string("This take does not say where it was recorded. Going to Suburbia, where Free Skate starts.")
                                   : "Going to " + director::Spoken(place) + (who > 1 ? std::string(" as ") + dolly::kSkaters[who].name : "") + ".") +
         (asked >= 0 && who != asked ? std::string(" ") + dolly::kSkaters[asked].name + " is not unlocked yet." : "");
}

void Travel(PPCContext& ctx, float seconds) {
  std::string problem;
  // The one on the board is being changed under a take that may be on screen.
  if (bool last = false; level::Swapping(last) && !director::Again(ctx, last)) ui::Say(director::Get().note);
  switch (level::Step(ctx, seconds, problem)) {
    case level::Trip::There:
      Lobby(ctx);
      SetMenu(ctx, true);
      // The way it was filmed first; the right mouse button flies on from there.
      if (ui::Run(StageNow(ctx), "play 1")) SetView(ctx, false);
      break;
    case level::Trip::Failed: ui::Say(problem); break;
    default:
      if (!problem.empty()) ui::Say(problem), g_roster.wait = 0;
  }
}

// One command, on the title's thread: from the menu, a key or the pipe.
std::string Execute(PPCContext& ctx, const std::string& line) {
  std::istringstream in(line);
  std::string word;
  in >> word;
  if (g_lobby && (word == "rec" || word == "play" || word == "cinematic" || word == "free" || word == "fly" || word == "freeze" || word == "hide" || word == "view" || line == "export start" || line == "export frame") && line != "play 0" && line != "free 0" && line != "rec 0")
    return "error: Open a take first. Dolly takes you to where it was recorded.";
  if (level::Changing() && (line == "rec 1" || word == "cinematic" || line == "export start")) return "error: The skater is still being changed. Try again in a moment.";
  if (word == "go") {
    std::string take;
    std::getline(in >> std::ws, take);
    return Go(ctx, take);
  }
  if (word == "add") {
    if (g_adding.exchange(true)) return "error: The window for that is open already.";
    const HANDLE thread = CreateThread(nullptr, 0, [](void* window) -> DWORD {
      const std::string said = director::AddFiles(window);
      auto job = std::make_shared<Job>();
      job->run = [said](PPCContext&) {
        if (!said.empty()) ui::Say(said);
        return std::string();
      };
      {
        std::lock_guard lock(g_jobs_lock);
        g_jobs.push_back(job);
      }
      g_adding = false;
      return 0;
    }, GetForegroundWindow(), 0, nullptr);
    if (thread) CloseHandle(thread);
    else g_adding = false;
    return Describe(ctx);
  }
  if (word == "skater") {
    in >> word;
    return SetSkater(ctx, word);
  }
  if (word == "state") return Describe(ctx);
  if (word == "undo" || word == "redo") return StepBack(ctx, word == "undo");
  if (word == "free" || word == "freeze" || word == "hud" || word == "menu") {
    int on = 0;
    if (!(in >> on)) return "error: say 0 or 1";
    if (word == "free") SetFree(ctx, on != 0);
    if (word == "hud") g_hide_hud = !on;
    if (word == "menu") {
      if (g_before.on) StayHere(ctx);
      SetMenu(ctx, on != 0);
    }
    if (word == "freeze") {
      g_frozen = on != 0;
      ApplySpeed(ctx);
    }
    return Describe(ctx);
  }
  if (word == "fly") {
    int on = 0;
    if (!(in >> on)) return "error: say 0 or 1";
    if (!g_menu) return Describe(ctx);
    if (g_flying = on != 0; on) SetFree(ctx, true);
    else if (window::PointerLocked()) ui::Say("The game holds the mouse. Start it without its own mouse control to use the menu.");
    return Describe(ctx);
  }
  if (word == "hide") return SetHidden(ctx, !g_clean), Describe(ctx);
  if (word == "folder") {
    const std::filesystem::path folder = director::Folder();
    if (folder.empty()) return "error: Dolly's folder was not found";
    std::error_code ignored;
    for (const char* sub : {"takes", "paths", "looks", "luts"}) std::filesystem::create_directories(folder / sub, ignored);
    director::OpenFolder(folder);
    return Describe(ctx);
  }
  if (word == "level") return camera::Level(), Describe(ctx);
  if (word == "fullscreen") return window::ToggleFullScreen(), Describe(ctx);
  if (word == "cinematic") {
    if (exporter::Now().running) return "error: Stop the export first.";
    if (!g_before.on) return StartShow(ctx, "cinematic");
    // Stopped by hand: the take waits here.
    if (std::string reply; g_before.playing || g_before.menu) director::Command(ctx, "pause 1", reply), director::Command(ctx, Format("seek %.6f", director::Get().clock), reply);
    else director::Command(ctx, "play 0", reply);
    return Describe(ctx);
  }
  if (word == "view") {
    in >> word;
    if (word != "own" && word != "path") return "error: view own or path";
    return SetView(ctx, word == "own"), Describe(ctx);
  }
  if (word == "speed") {
    float v = 1;
    if (!(in >> v) || !(v > 0.f && v <= 4.f)) return "error: speed is 0.01 to 4";
    g_speed = v;
    ApplySpeed(ctx);
    return Describe(ctx);
  }
  if (word == "flyspeed") {
    float v = 0;
    if (!(in >> v) || !(v >= 0.1f && v <= 100.f)) return "error: flying speed is 0.1 to 100 metres a second";
    g_fly_speed = v;
    return Describe(ctx);
  }
  if (word == "place") {
    camera::Shot s;
    if (!(in >> s.position.x >> s.position.y >> s.position.z >> s.angles.yaw >> s.angles.pitch >> s.angles.roll >> s.fov)) return "error: place x y z yaw pitch roll fov";
    camera::Place(s);
    return Describe(ctx);
  }
  if (line == "export start" && g_before.on) return "error: Stop the cinematic first.";
  if ((line == "export start" || line == "export frame") && !g_before.on) return StartShow(ctx, line);
  std::string reply;
  return exporter::Command(ctx, line, reply) || quality::Command(line, reply) || looks::Command(line, reply) || director::Command(ctx, line, reply) ? reply : std::string("error: unknown command");
}

std::string Command(const std::string& line) {
  std::istringstream in(line);
  std::string word;
  in >> word;
  if (word == "unload") {
    if (g_adding) return "error: Close the window that asks for files first.";
    const std::string left = OnTitleThread([](PPCContext& ctx) {
      exporter::Leave();
      SetFree(ctx, false);
      director::Leave(ctx);
      lighting::Leave(ctx);
      looks::Leave(ctx);
      quality::Leave();
      input::KeepFromGame(false);
      g_speed = 1;
      g_frozen = g_hide_hud = g_clean = false;
      Hide();
      ApplySpeed(ctx);
      return std::string("Dolly is leaving the game.");
    });
    // Its code stays for as long as the title may still be in it.
    if (left.rfind("error: ", 0) != 0) SetEvent(g_leave);
    return left;
  }
#ifdef DOLLY_DEV
  // Keyboard and mouse as if from Windows, and a picture with the menu in it, for tests on a desktop nobody sees.
  if (word == "key!" || word == "button!" || word == "wheel!" || word == "mouse!" || word == "type!" || word == "turn!") {
    int a = 0, b = 0;
    in >> a >> b;
    static LPARAM at = 0;
    if (word == "key!") window::Post(b ? WM_KEYDOWN : WM_KEYUP, a, 0);
    if (word == "type!") window::Post(WM_CHAR, a, 0);
    if (word == "mouse!") window::Post(WM_MOUSEMOVE, 0, at = MAKELPARAM(a, b));
    if (word == "button!") window::Post((a == 2 ? WM_MBUTTONDOWN : a ? WM_RBUTTONDOWN : WM_LBUTTONDOWN) + !b, 0, at);
    if (word == "turn!") window::Turn(a, b);
    if (word == "wheel!") window::Post(WM_MOUSEWHEEL, MAKEWPARAM(0, a * WHEEL_DELTA), at);
    return "ok";
  }
  if (word == "movers!") {
    float seconds = 0;
    std::string file;
    in >> seconds >> std::ws;
    std::getline(in, file);
    return OnTitleThread([=](PPCContext&) {
      if (g_movers || fopen_s(&g_movers, file.c_str(), "w")) return std::string("error: busy or no such place");
      g_movers_left = seconds;
      return std::string("ok");
    });
  }
  if (word == "cover!") return window::Cover() ? "ok" : "error: no window";
  // "pad! <buttons, hex> <milliseconds> <left stick up>": as if on the controller.
  if (word == "pad!") {
    unsigned buttons = 0;
    int ms = 100, up = 0;
    in >> std::hex >> buttons >> std::dec >> ms >> up;
    input::Press(buttons, ms, up);
    return "ok";
  }
  if (word == "quality!") return OnTitleThread([](PPCContext&) { return quality::Describe(); });
  if (word == "depths!") {
    int only = -1;
    in >> only;
    float planes[2];
    camera::Planes(planes[0], planes[1]);
    const std::string seen = dolly::effects::DepthsSeen(only);
    return Format("near %g far %g focus %g | ", planes[0], planes[1], looks::FocusNow()) + seen;
  }
  if (word == "shot!") return overlay::Shot(line.substr(6)) ? "ok" : "error: no picture";
#endif
#ifdef DOLLY_DEV
  if (word == "peek") {
    std::uint32_t at = 0;
    int words = 4;
    in >> std::hex >> at >> std::dec >> words;
    return OnTitleThread([=](PPCContext&) {
      std::string out;
      for (int i = 0; i < words && i < 4096; ++i) {
        std::uint32_t v = 0;
        if (!guest::ReadU32(at + i * 4, v)) return out + "unmapped";
        out += Format("%08X ", v);
      }
      return out;
    });
  }
  // "skip <function>": it does nothing until the next skip.
  if (word == "skip") {
    std::uint32_t f = 0;
    in >> std::hex >> f;
    return OnTitleThread([=](PPCContext&) {
      (void)g_skip.Remove();
      return std::string(!f || Hook(g_skip, "skip", f, Skipped) ? "ok" : "error: no hook");
    });
  }
  // "poke <address> <hex words...>"
  if (word == "poke") {
    std::uint32_t at = 0, v = 0;
    in >> std::hex >> at;
    std::vector<std::uint32_t> words;
    while (in >> v) words.push_back(v);
    return OnTitleThread([=](PPCContext&) {
      for (std::size_t i = 0; i < words.size(); ++i) guest::WriteU32(at + static_cast<std::uint32_t>(i) * 4, words[i]);
      return std::string("ok");
    });
  }
  if (word == "trace") {
    std::uint32_t f = 0, match = 0;
    int calls = 10;
    in >> std::hex >> f >> std::dec >> calls >> std::hex >> match;
    return StartTrace(f, calls, match);
  }
  // "lights!": every light. "objects! <type>": what the world is made of, by type, or the objects of one type.
  if (word == "lights!") return OnTitleThread([](PPCContext&) {
    std::uint32_t list = 0, count = 0;
    guest::ReadU32(0x82778F20, list), guest::ReadU32(0x82778F24, count);
    std::string out = Format("%u lights\n", count);
    for (std::uint32_t i = 0; i < count && i < 400; ++i) {
      std::uint32_t light = 0, key = 0, data = 0, flags = 0, kind = 0;
      float v[24] = {};
      guest::ReadU32(list + i * 8, light), guest::ReadU32(list + i * 8 + 4, key), guest::ReadU32(light + 0x30, data), guest::ReadU32(light + 8, flags), guest::ReadU32(light + 0x34, kind);
      guest::ReadFloats(data, v, 24);
      out += Format("%08X at %08X flags %X 34:%X col %.2f %.2f %.2f %.2f pos %.1f %.1f %.1f %.1f dir %.2f %.2f %.2f %.2f |", key, light, flags, kind, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11]);
      for (int k = 12; k < 24; ++k) out += Format(" %.3g", v[k]);
      out += "\n";
    }
    return out;
  });
  if (word == "objects!") {
    std::uint32_t only = 0;
    in >> std::hex >> only;
    return OnTitleThread([=](PPCContext& ctx) {
      std::uint32_t manager = 0;
      guest::ReadU32(0x82750260, manager);
      struct Kind { std::uint32_t type; int count; std::string first; };
      std::vector<Kind> kinds;
      for (std::uint32_t c = guest::Call(ctx, 0x82223668, {manager, 0x286A8D26}).r3, i = 0; c && i < 4000; ++i, guest::ReadU32(c + 0x14, c)) {
        std::uint32_t object = 0, type = 0, name = 0, flags = 0;
        float at[3] = {};
        if (!guest::ReadU32(c + 0xC, object)) break;
        guest::ReadU32(object + 0x1C, type), guest::ReadU32(object + 0x28, name), guest::ReadU32(object + 0x134, flags), guest::ReadFloats(object + 0x70, at, 3);
        const std::string line = Format("%08X name %08X flags %X at %.0f %.0f %.0f", object, name, flags, at[0], at[1], at[2]);
        auto k = std::find_if(kinds.begin(), kinds.end(), [&](const Kind& k) { return only ? false : k.type == type; });
        if (only && type != only) continue;
        if (k == kinds.end()) kinds.push_back({type, 1, line});
        else ++k->count;
      }
      std::string out;
      for (const Kind& k : kinds) out += Format("%08X x%d ", k.type, k.count) + k.first + "\n";
      return out;
    });
  }
  // "find <hex words...>": where a run of words sits in the title's heaps.
  if (word == "find") {
    std::vector<std::uint32_t> want;
    for (std::uint32_t v = 0; in >> std::hex >> v;) want.push_back(_byteswap_ulong(v));
    return OnTitleThread([=](PPCContext&) {
      std::string out;
      std::vector<std::uint32_t> page(1024 + 16);
      int found = 0;
      for (std::uint64_t at = 0x30000000; at < 0xC0000000 && found < 60; at += 4096) {
        if (at == 0x50000000) at = 0x82000000;
        if (at == 0x83000000) at = 0xA0000000;
        if (!guest::Read(static_cast<std::uint32_t>(at), page.data(), 4096)) continue;
        for (std::size_t i = 0; i + want.size() <= 1024; ++i)
          if (page[i] == want[0] && std::equal(want.begin(), want.end(), page.begin() + i)) out += Format("%08X ", static_cast<std::uint32_t>(at + i * 4)), ++found;
      }
      return out + "end";
    });
  }
  if (word == "poke") {
    std::uint32_t at = 0, v = 0;
    in >> std::hex >> at >> v;
    return OnTitleThread([=](PPCContext&) { return std::string(guest::WriteU32(at, v) ? "ok" : "unmapped"); });
  }
  if (word == "call") {
    std::uint32_t f = 0, a[6] = {};
    double f1 = 0;
    in >> std::hex >> f;
    for (auto& v : a) in >> v;
    in.clear();
    if (const auto at = line.find("f1="); at != std::string::npos) f1 = std::atof(line.c_str() + at + 3);
    return OnTitleThread([=](PPCContext& ctx) {
      const guest::Result r = guest::Call(ctx, f, {a[0], a[1], a[2], a[3], a[4], a[5]}, f1);
      return Format("r3 %08X f1 %g", r.r3, r.f1);
    });
  }
#endif
  return OnTitleThread([=](PPCContext& ctx) {
    const std::string reply = Execute(ctx, line);
    if (reply.rfind("error: ", 0) != 0) ui::Noticed(line);
    return reply;
  });
}

bool Hook(kinhook::hooks::InlineHook& hook, const char* name, std::uint32_t function, guest::Func detour) {
  kinhook::hooks::InlineHookConfig c;
  c.name = name;
  c.target = reinterpret_cast<uintptr_t>(guest::Find(function));
  c.detour = reinterpret_cast<uintptr_t>(detour);
  c.owner = {0xD0117, function};
  if (!c.target) return false;
  const auto status = hook.Install(c);
  Log("hook %s %08X: %s", name, function, status.ok() ? "ok" : status.detail.c_str());
  return status.ok();
}

// ---- start-up
kinhook::hooks::IatHook g_thread_hook;
std::atomic<void*> g_seen_thread{nullptr};
void* ThreadStateGet() {
  void* thread = guest::CurrentThread();
  if (thread) g_seen_thread.store(thread, std::memory_order_relaxed);
  return thread;
}

bool AttachToTitle() {
  kinhook::hooks::IatHookConfig config;
  config.name = "ThreadState::Get";
  config.import_dll = "rexkernel.dll";
  config.import_function = "?Get@ThreadState@kernel@rex@@SAPEAV123@XZ";
  config.detour = reinterpret_cast<uintptr_t>(&ThreadStateGet);
  config.owner = {0xD0117, 1};
  if (!g_thread_hook.Install(config).ok()) return false;
  for (int i = 0; i < 600 && !guest::Attached(); ++i) {
    guest::Attach(g_seen_thread.load());
    Sleep(50);
  }
  return g_thread_hook.Remove().ok() && guest::Attached();
}

// The folder the port was told to run, or where its launcher puts the files.
std::filesystem::path GameData() {
  std::filesystem::path found;
  int count = 0;
  if (LPWSTR* args = CommandLineToArgvW(GetCommandLineW(), &count)) {
    constexpr std::wstring_view name = L"--game_data_root=";
    for (int i = 1; i < count; ++i)
      if (std::wstring_view(args[i]).starts_with(name)) found = args[i] + name.size();
    LocalFree(args);
  }
  wchar_t local[MAX_PATH];
  if (found.empty() && GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) found = std::filesystem::path(local) / L"project8native" / L"game";
  return found;
}

DWORD WINAPI Main(void* self) {
  wchar_t path[MAX_PATH];
  GetModuleFileNameW(static_cast<HMODULE>(self), path, MAX_PATH);
  g_log = _wfsopen(std::filesystem::path(path).replace_filename(L"dolly.log").c_str(), L"w", _SH_DENYWR);
  GetModuleFileNameW(nullptr, path, MAX_PATH);
  Log("Project 8 Dolly " DOLLY_VERSION);
  if (const std::string problem = dolly::BuildProblem(std::filesystem::path(path).parent_path()); !problem.empty()) {
    Log("refused: %s", problem.c_str());
    return 1;
  }
  // Two copies from two folders would hook each other.
  const HANDLE only = CreateMutexW(nullptr, FALSE, (L"Project8Dolly-in-" + std::to_wstring(GetCurrentProcessId())).c_str());
  if (only && GetLastError() == ERROR_ALREADY_EXISTS) {
    CloseHandle(only);
    Log("refused: another Dolly is in this game already");
    return 1;
  }
  // Gone without a trace, so that it can be loaded again.
  const auto refuse = [&]() -> DWORD {
    if (g_log) std::fclose(g_log);
    g_log = nullptr;
    if (only) CloseHandle(only);
    Sleep(500);
    FreeLibraryAndExitThread(static_cast<HMODULE>(self), 1);
  };
  QueryPerformanceFrequency(&g_frequency);
  if (!guest::Bind() || !AttachToTitle()) {
    Log("refused: could not attach to the title");
    return 1;
  }
  // Dolly may be loaded while the game is still starting.
  auto commands = guest::ScriptCommands();
  for (int i = 0; i < 240 && commands.size() != 1521; ++i) Sleep(500), commands = guest::ScriptCommands();
  Log("attached, %zu script commands", commands.size());
  if (commands.size() != 1521) {
    Log("refused: the title is not the supported disc version");
    return refuse();
  }
  dolly::art::Load(GameData());
  Log("menu: the game's letters %s", dolly::art::Letters() ? "read" : "not found, using Windows'");
  if (const auto folder = director::Folder(); !folder.empty()) ui::LoadKeys(folder / L"keys.txt");
  quality::Load();
  if (std::string with; director::ReadFile(WithFile(), with)) g_with = dolly::SkaterById(with);
  std::string problem;
  bool drawing = false;
  for (int i = 0; i < 120 && !(drawing = window::Install() && overlay::Install(problem)); ++i) Sleep(500);
  if (!drawing) {
    Log("refused: %s", problem.empty() ? "the game has no window" : problem.c_str());
    window::Remove();
    return overlay::Remove() ? refuse() : 1;
  }
  if (!input::Install() || !Hook(g_hud_hook, "hud", kDrawHud, DrawHud) || !Hook(g_clock_hook, "clock", kRunTasks, RunTasks) || !Hook(g_draw_hook, "frame", kDrawFrame, DrawFrame)) {
    Log("refused: a hook did not install");
    (void)g_hud_hook.Remove();
    (void)g_clock_hook.Remove();
    input::Remove();
    window::Remove();
    overlay::Remove();
    return 1;
  }
  g_leave = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  dolly::pipe::Start(Command);
  ui::Say("Press [@free-camera] for Dolly");
  Log("ready");
  WaitForSingleObject(g_leave, INFINITE);
  dolly::pipe::Stop();
  CloseHandle(g_leave);  // only commands set it, and there are no more of them
  g_leave = nullptr;
  input::Remove();
#ifdef DOLLY_DEV
  for (Trace& t : g_traces)
    if (t.function) (void)t.hook.Remove();
  (void)g_skip.Remove();
#endif
  const auto frame = g_draw_hook.Remove(), hud = g_hud_hook.Remove(), clock = g_clock_hook.Remove();
  const std::string window = window::Remove();
  const bool picture_free = overlay::Remove();
  Log("left: frame hook %s, hud hook %s, window %s, picture %d", frame.ok() ? "removed" : frame.detail.c_str(), hud.ok() ? "removed" : hud.detail.c_str(), window.c_str(), picture_free);
  if (g_log) std::fclose(g_log);  // none when another game holds the file
  g_log = nullptr;
  if (only) CloseHandle(only);
  if (!frame.ok() || !hud.ok() || !clock.ok() || !picture_free) return 1;  // still in use somewhere, so the code has to stay
  Sleep(500);  // the import hook's last caller may still be on its way out
  FreeLibraryAndExitThread(static_cast<HMODULE>(self), 0);
}
}  // namespace

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, void*) {
  if (reason == DLL_PROCESS_ATTACH) {
    DisableThreadLibraryCalls(self);
    if (HANDLE t = CreateThread(nullptr, 0, Main, self, 0, nullptr)) CloseHandle(t);
  }
  return TRUE;
}
