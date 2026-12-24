// Dolly's in-game half: attaches to the title, hooks one drawn frame, and answers commands.
#include <windows.h>
#include <shellapi.h>

#include <atomic>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <sstream>
#include <vector>

#include "core/build_check.h"
#include "kinhook/kinhook.hpp"
#include "plugin/camera.h"
#include "plugin/director.h"
#include "plugin/guest.h"
#include "plugin/input.h"
#include "plugin/overlay.h"
#include "plugin/pipe.h"
#include "plugin/window.h"
#include "ui/art.h"
#include "ui/menu.h"

namespace {
namespace guest = dolly::guest;
namespace camera = dolly::camera;
namespace input = dolly::input;
namespace overlay = dolly::overlay;
namespace ui = dolly::ui;
namespace window = dolly::window;
namespace director = dolly::director;

constexpr std::uint32_t kDrawFrame = 0x822FA7F8;  // particles, world, then the 2D layer
constexpr std::uint32_t kDrawHud = 0x822FFAB8;
constexpr std::uint32_t kSetSpeed = 0x8222A818;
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
kinhook::hooks::InlineHook g_draw_hook, g_hud_hook;
bool g_hide_hud = false, g_frozen = false;
float g_speed = 1, g_fly_speed = 6;
bool g_menu = false;
bool g_flying = false;   // with the menu up, the mouse turns the camera instead of moving the pointer
bool g_clean = false;    // F2: nothing is drawn on the picture
bool g_undoing = false;  // Z went down with Ctrl, so it does not roll the camera
bool g_turning = false;  // the right mouse button is held in the picture
LARGE_INTEGER g_last_time{}, g_frequency{};
std::uint64_t g_frames = 0;
#ifdef DOLLY_DEV
std::atomic<bool> g_drawing{false};
#endif

void ApplySpeed(PPCContext& ctx) { guest::Call(ctx, kSetSpeed, {}, g_frozen ? 0.0 : g_speed); }
void SetFree(PPCContext& ctx, bool on) {
  camera::SetFree(on);
  if (!on && g_frozen) {
    g_frozen = false;
    ApplySpeed(ctx);
  }
}

void Hide() {
  g_menu = g_flying = g_turning = false;
  ui::Closed();
}
// F8 opens straight into the free camera, and closing it gives the title its own camera back.
std::string Execute(PPCContext& ctx, const std::string& line);
void SetMenu(PPCContext& ctx, bool on) {
  if (!on && g_menu) Hide();
  if (!on && director::Get().playing) Execute(ctx, "play 0");
  g_menu = g_flying = on;
  g_clean = g_turning = false;
  SetFree(ctx, on);
}


ui::Stage StageNow(PPCContext& ctx) {
  ui::Stage s;
  s.open = g_menu;
  s.frozen = g_frozen;
  s.hud = !g_hide_hud;
  s.flying = g_menu && g_flying && camera::Free();
  s.looking = g_turning;
  s.clean = g_clean;
  s.speed = g_speed;
  s.fly_speed = g_fly_speed;
  s.run = [&ctx](const std::string& line) { return Execute(ctx, line); };
  return s;
}

// The keyboard and mouse, once a frame. The controller stays with the skater.
void Controls(PPCContext& ctx, const window::Input& in, const overlay::Focus& focus, float seconds) {
  const ui::Stage stage = StageNow(ctx);
  const bool working = g_menu || g_clean || camera::Free();
  const bool ctrl = in.held[VK_CONTROL], shift = in.held[VK_SHIFT];
  camera::Flight fly;
  for (const window::Event& e : in.events) {
    if (e.type == window::Event::kButton && e.code == 1) {
      g_turning = e.down && g_menu && !g_flying && !focus.mouse;
      if (g_turning && !camera::Free()) SetFree(ctx, true);
    }
    // A click means they want the pointer.
    if (e.type == window::Event::kButton && e.code == 0 && e.down && stage.flying) g_flying = false;
    if (e.type == window::Event::kBlur) g_turning = g_undoing = false;
    if (e.type == window::Event::kKey && e.code == 'Z' && !e.repeat) g_undoing = e.down && ctrl;
    if (e.type == window::Event::kWheel && !focus.mouse) fly.zoom += e.y;
    if (e.type != window::Event::kKey || !e.down) continue;
    const director::Status d = director::Get();
    if (working && !focus.typing) {
      if (e.code == VK_LEFT) ui::Scrub(stage, d.clock - (shift ? 1.0 : 1 / 60.0));
      if (e.code == VK_RIGHT) ui::Scrub(stage, d.clock + (shift ? 1.0 : 1 / 60.0));
    }
    if (e.repeat) continue;
    switch (e.code) {
      case VK_F2:  // the free camera with nothing on the picture
        if (g_menu) Hide(), g_clean = true;
        else SetFree(ctx, g_clean = !camera::Free());
        if (!g_clean && d.playing && d.paused) Execute(ctx, "play 0");  // or the skater would stay stuck in the take
        break;
      case VK_F6: Execute(ctx, g_frozen ? "freeze 0" : "freeze 1"); break;
      case VK_F8: SetMenu(ctx, !g_menu); break;
      case VK_F11: ui::Run(stage, d.recording ? "rec 0" : "rec 1"); break;
      case VK_F12: ui::Run(stage, d.playing ? "play 0" : "play 1"); break;
    }
    if (!working || focus.typing) continue;
    switch (e.code) {
      case VK_ESCAPE: if (g_menu) SetMenu(ctx, false); break;
      case VK_TAB:
        if (!g_menu) break;
        g_flying = !stage.flying;
        if (g_flying) SetFree(ctx, true);
        else if (window::PointerLocked()) ui::Say("The game holds the mouse. Turn off mouse control in its launcher to use the menu.");
        break;
      case VK_SPACE: if (d.playing) Execute(ctx, d.paused ? "pause 0" : "pause 1"); break;
      case VK_HOME: ui::Scrub(stage, 0); break;
      case VK_END: ui::Scrub(stage, d.length); break;
      case 'K': ui::AddKey(stage); break;
      case 'Z': if (ctrl) ui::Run(stage, shift ? "path redo" : "path undo"); break;
      case 'Y': if (ctrl) ui::Run(stage, "path redo"); break;
    }
  }
  if (!g_menu) g_turning = false;
  if (g_clean && !camera::Free() && !director::Get().playing) g_clean = false;  // back to plain skating
  if (!focus.typing) {
    const auto axis = [&](int plus, int minus) { return (in.held[plus] ? 1.f : 0.f) - (in.held[minus] ? 1.f : 0.f); };
    fly.move = {axis('D', 'A'), axis('E', 'Q'), axis('W', 'S')};
    if (!ctrl && !g_undoing) fly.roll = axis('C', 'Z');
  }
  fly.look_x = in.look_x;
  fly.look_y = in.look_y;
  fly.speed = g_fly_speed * (shift ? 4.f : 1.f) * (ctrl ? 0.2f : 1.f);
  camera::Fly(fly, seconds);
  window::Set({g_menu, camera::Free() && (!g_menu || g_flying || g_turning), g_menu || g_clean || camera::Free()});
}

void DrawFrame(PPCContext& ctx, std::uint8_t* base) {
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  const float seconds = g_last_time.QuadPart ? static_cast<float>(now.QuadPart - g_last_time.QuadPart) / g_frequency.QuadPart : 0.f;
  g_last_time = now;
  ++g_frames;
  RunJobs(ctx);
  const window::Input in = window::Take();
  const bool signs = ui::HasSigns();
  const overlay::Focus focus = overlay::Frame(in, seconds, g_menu || signs, [&](float scale) { ui::Draw(StageNow(ctx), scale); });
  Controls(ctx, in, focus, seconds);
  input::KeepFromGame(director::WantsPad());
  camera::Shot title;
  float game_seconds = 0;
  guest::ReadFloat(kFrameSeconds, game_seconds);
  const bool world = camera::Observe(title);
  if (world) director::BeforeDraw(ctx, title, game_seconds, seconds);
#ifdef DOLLY_DEV
  g_drawing = true;
#endif
  g_draw_hook.Original<guest::Func>()(ctx, base);
#ifdef DOLLY_DEV
  g_drawing = false;
#endif
  if (world) director::AfterDraw(ctx);
}

void DrawHud(PPCContext& ctx, std::uint8_t* base) {
  if (!g_hide_hud) g_hud_hook.Original<guest::Func>()(ctx, base);
}

std::string Format(const char* format, ...) {
  char text[1024];
  va_list args;
  va_start(args, format);
  std::vsnprintf(text, sizeof text, format, args);
  va_end(args);
  return text;
}

std::string Describe(PPCContext&) {
  const camera::Shot s = camera::Current();
  return Format("frame %llu free %d frozen %d hud %d speed %.3f pos %.3f %.3f %.3f ang %.5f %.5f %.5f fov %.3f", g_frames, camera::Free(), g_frozen, !g_hide_hud,
                g_speed, s.position.x, s.position.y, s.position.z, s.angles.yaw, s.angles.pitch, s.angles.roll, s.fov) + "\n" + director::Describe();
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

// One command, on the title's thread: from the menu, a key or the pipe.
std::string Execute(PPCContext& ctx, const std::string& line) {
  std::istringstream in(line);
  std::string word;
  in >> word;
  if (word == "state") return Describe(ctx);
  if (word == "free" || word == "freeze" || word == "hud" || word == "menu") {
    int on = 0;
    if (!(in >> on)) return "error: say 0 or 1";
    if (word == "free") SetFree(ctx, on != 0);
    if (word == "hud") g_hide_hud = !on;
    if (word == "menu") SetMenu(ctx, on != 0);
    if (word == "freeze") {
      g_frozen = on != 0;
      ApplySpeed(ctx);
    }
    return Describe(ctx);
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
  std::string reply;
  return director::Command(ctx, line, reply) ? reply : std::string("error: unknown command");
}

std::string Command(const std::string& line) {
  std::istringstream in(line);
  std::string word;
  in >> word;
  if (word == "unload") {
    const std::string left = OnTitleThread([](PPCContext& ctx) {
      SetFree(ctx, false);
      director::Leave();
      input::KeepFromGame(false);
      g_speed = 1;
      g_frozen = g_hide_hud = g_clean = false;
      Hide();
      ApplySpeed(ctx);
      return std::string("Dolly is leaving the game.");
    });
    SetEvent(g_leave);
    return left;
  }
#ifdef DOLLY_DEV
  // Keyboard and mouse as if from Windows, and a picture with the menu in it, for tests on a desktop nobody sees.
  if (word == "key!" || word == "button!" || word == "wheel!" || word == "mouse!" || word == "type!") {
    int a = 0, b = 0;
    in >> a >> b;
    static LPARAM at = 0;
    if (word == "key!") window::Post(b ? WM_KEYDOWN : WM_KEYUP, a, 0);
    if (word == "type!") window::Post(WM_CHAR, a, 0);
    if (word == "mouse!") window::Post(WM_MOUSEMOVE, 0, at = MAKELPARAM(a, b));
    if (word == "button!") window::Post((a ? WM_RBUTTONDOWN : WM_LBUTTONDOWN) + !b, 0, at);
    if (word == "wheel!") window::Post(WM_MOUSEWHEEL, MAKEWPARAM(0, a * WHEEL_DELTA), at);
    return "ok";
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
  if (word == "trace") {
    std::uint32_t f = 0, match = 0;
    int calls = 10;
    in >> std::hex >> f >> std::dec >> calls >> std::hex >> match;
    return StartTrace(f, calls, match);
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
  return OnTitleThread([=](PPCContext& ctx) { return Execute(ctx, line); });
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
  if (const std::string problem = dolly::BuildProblem(std::filesystem::path(path).parent_path()); !problem.empty()) {
    Log("refused: %s", problem.c_str());
    return 1;
  }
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
    return 1;
  }
  dolly::art::Load(GameData());
  Log("menu: the game's letters %s", dolly::art::Letters() ? "read" : "not found, using Windows'");
  std::string problem;
  bool drawing = false;
  for (int i = 0; i < 120 && !(drawing = window::Install() && overlay::Install(problem)); ++i) Sleep(500);
  if (!drawing) {
    Log("refused: %s", problem.empty() ? "the game has no window" : problem.c_str());
    window::Remove();
    overlay::Remove();
    return 1;
  }
  if (!input::Install() || !Hook(g_hud_hook, "hud", kDrawHud, DrawHud) || !Hook(g_draw_hook, "frame", kDrawFrame, DrawFrame)) {
    Log("refused: a hook did not install");
    (void)g_hud_hook.Remove();
    input::Remove();
    window::Remove();
    overlay::Remove();
    return 1;
  }
  g_leave = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  dolly::pipe::Start(Command);
  ui::Say("Press [F8] for Dolly");
  Log("ready");
  WaitForSingleObject(g_leave, INFINITE);
  dolly::pipe::Stop();
  input::Remove();
#ifdef DOLLY_DEV
  for (Trace& t : g_traces)
    if (t.function) (void)t.hook.Remove();
#endif
  const auto frame = g_draw_hook.Remove(), hud = g_hud_hook.Remove();
  const bool window_free = window::Remove(), picture_free = overlay::Remove();
  Log("left: frame hook %s, hud hook %s, window %d, picture %d", frame.ok() ? "removed" : frame.detail.c_str(), hud.ok() ? "removed" : hud.detail.c_str(), window_free, picture_free);
  std::fclose(g_log);
  if (!frame.ok() || !hud.ok() || !window_free || !picture_free) return 1;  // still in use somewhere, so the code has to stay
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
