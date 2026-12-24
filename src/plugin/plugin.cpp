// Dolly's in-game half: attaches to the title, hooks one drawn frame, and answers commands.
#include <windows.h>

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
#include "plugin/pipe.h"

namespace {
namespace guest = dolly::guest;
namespace camera = dolly::camera;
namespace input = dolly::input;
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
float g_speed = 1;
std::uint16_t g_last_buttons = 0;
unsigned g_last_keys = 0;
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

bool GameHasFocus() {
  DWORD pid = 0;
  GetWindowThreadProcessId(GetForegroundWindow(), &pid);
  return pid == GetCurrentProcessId();
}

void Hotkeys(PPCContext& ctx, const input::Pad& pad) {
  const std::uint16_t pressed = pad.buttons & ~g_last_buttons;
  // Both sticks is Nail the Trick in this game, so the camera takes Back and Y together.
  constexpr std::uint16_t kToggle = input::kBack | input::kY;
  const bool toggle = (pad.buttons & kToggle) == kToggle && (g_last_buttons & kToggle) != kToggle;
  g_last_buttons = pad.buttons;
  unsigned keys = 0;
  if (GameHasFocus())
    for (int i = 0; const int vk : {VK_F2, VK_F6, VK_F8, VK_F11, VK_F12}) keys |= (GetAsyncKeyState(vk) < 0 ? 1u : 0u) << i++;
  const unsigned down = keys & ~g_last_keys;
  g_last_keys = keys;
  if (toggle || (down & 1)) SetFree(ctx, !camera::Free());
  if ((down & 2) || (camera::Free() && (pressed & input::kB))) {
    g_frozen = !g_frozen;
    ApplySpeed(ctx);
  }
  if (down & 8) director::ToggleRecording(ctx);
  if (down & 16) director::TogglePlayback(ctx);
  if ((down & 4) || (camera::Free() && !(pad.buttons & input::kBack) && (pressed & input::kY))) g_hide_hud = !g_hide_hud;
}

void DrawFrame(PPCContext& ctx, std::uint8_t* base) {
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  const float seconds = g_last_time.QuadPart ? static_cast<float>(now.QuadPart - g_last_time.QuadPart) / g_frequency.QuadPart : 0.f;
  g_last_time = now;
  ++g_frames;
  RunJobs(ctx);
  const input::Pad pad = input::Read();
  Hotkeys(ctx, pad);
  input::KeepFromGame(camera::Free() || director::WantsPad());
  camera::Fly(pad, seconds);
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
      g_frozen = g_hide_hud = false;
      ApplySpeed(ctx);
      return std::string("Dolly is leaving the game.");
    });
    SetEvent(g_leave);
    return left;
  }
  if (word == "state") return OnTitleThread(Describe);
  if (word == "free" || word == "freeze" || word == "hud") {
    int on = 0;
    if (!(in >> on)) return "error: say 0 or 1";
    return OnTitleThread([=](PPCContext& ctx) {
      if (word == "free") SetFree(ctx, on != 0);
      if (word == "hud") g_hide_hud = !on;
      if (word == "freeze") {
        g_frozen = on != 0;
        ApplySpeed(ctx);
      }
      return Describe(ctx);
    });
  }
  if (word == "speed") {
    float v = 1;
    if (!(in >> v) || !(v > 0.f && v <= 4.f)) return "error: speed is 0.01 to 4";
    return OnTitleThread([=](PPCContext& ctx) {
      g_speed = v;
      ApplySpeed(ctx);
      return Describe(ctx);
    });
  }
  if (word == "place") {
    camera::Shot s;
    if (!(in >> s.position.x >> s.position.y >> s.position.z >> s.angles.yaw >> s.angles.pitch >> s.angles.roll >> s.fov)) return "error: place x y z yaw pitch roll fov";
    return OnTitleThread([=](PPCContext& ctx) {
      camera::Place(s);
      return Describe(ctx);
    });
  }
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
  return OnTitleThread([=](PPCContext& ctx) {
    std::string reply;
    return director::Command(ctx, line, reply) ? reply : std::string("error: unknown command");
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
  const auto commands = guest::ScriptCommands();
  Log("attached, %zu script commands", commands.size());
  if (commands.size() != 1521) {
    Log("refused: the title is not the supported disc version");
    return 1;
  }
  if (!input::Install() || !Hook(g_hud_hook, "hud", kDrawHud, DrawHud) || !Hook(g_draw_hook, "frame", kDrawFrame, DrawFrame)) {
    Log("refused: a hook did not install");
    return 1;
  }
  g_leave = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  dolly::pipe::Start(Command);
  Log("ready");
  WaitForSingleObject(g_leave, INFINITE);
  dolly::pipe::Stop();
  input::Remove();
#ifdef DOLLY_DEV
  for (Trace& t : g_traces)
    if (t.function) (void)t.hook.Remove();
#endif
  const auto frame = g_draw_hook.Remove(), hud = g_hud_hook.Remove();
  Log("left: frame hook %s, hud hook %s", frame.ok() ? "removed" : frame.detail.c_str(), hud.ok() ? "removed" : hud.detail.c_str());
  std::fclose(g_log);
  if (!frame.ok() || !hud.ok()) return 1;  // still in use somewhere, so the code has to stay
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
