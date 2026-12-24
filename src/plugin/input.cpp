#include "plugin/input.h"

#include <windows.h>

#include <atomic>

#include "kinhook/kinhook.hpp"
#include "plugin/guest.h"

namespace dolly::input {
namespace {
kinhook::hooks::IatHook g_hook;
guest::Func g_original = nullptr;
std::atomic<bool> g_keep{false};
std::atomic<bool> g_release{false};  // still hiding held buttons after playback ended

#ifdef DOLLY_DEV
std::atomic<unsigned> g_buttons{0};
std::atomic<int> g_up{0};
std::atomic<ULONGLONG> g_until{0};
#endif

// XamInputGetState(user, flags, XINPUT_STATE*): packet, buttons, triggers and sticks, big-endian.
void GetState(PPCContext& ctx, std::uint8_t* base) {
  const auto user = static_cast<std::uint32_t>(ctx.r3), state = static_cast<std::uint32_t>(ctx.Gpr(5));
  g_original(ctx, base);
  std::uint8_t raw[6];
  if (user != 0 || static_cast<std::uint32_t>(ctx.r3) != 0 || !state || !guest::Read(state, raw, sizeof raw)) return;
#ifdef DOLLY_DEV
  if (GetTickCount64() < g_until) {
    raw[4] |= static_cast<std::uint8_t>(g_buttons >> 8), raw[5] |= static_cast<std::uint8_t>(g_buttons);
    guest::Write(state + 4, raw + 4, 2);
    if (const int up = g_up) {
      const std::uint8_t stick[2] = {static_cast<std::uint8_t>(up >> 8), static_cast<std::uint8_t>(up)};
      guest::Write(state + 10, stick, 2);
    }
  }
#endif
  bool hide = g_keep;
  if (!hide && g_release) {
    hide = raw[4] || raw[5];  // a button held while playback ends must not reach the skater
    if (!hide) g_release = false;
  }
  if (hide) {
    const std::uint8_t neutral[12] = {};
    guest::Write(state + 4, neutral, sizeof neutral);
  }
}
}  // namespace

bool Install() {
  g_original = reinterpret_cast<guest::Func>(GetProcAddress(GetModuleHandleW(L"rexkernel.dll"), "__imp__XamInputGetState"));
  if (!g_original) return false;
  kinhook::hooks::IatHookConfig c;
  c.name = "XamInputGetState";
  c.import_dll = "rexkernel.dll";
  c.import_function = "__imp__XamInputGetState";
  c.detour = reinterpret_cast<uintptr_t>(&GetState);
  c.owner = {0xD0117, 2};
  return g_hook.Install(c).ok();
}

#ifdef DOLLY_DEV
void Press(unsigned buttons, int milliseconds, int left_up) { g_buttons = buttons, g_up = left_up, g_until = GetTickCount64() + milliseconds; }
#endif

void Remove() { (void)g_hook.Remove(); }

void KeepFromGame(bool keep) {
  if (!keep && g_keep) g_release = true;
  g_keep = keep;
}
}  // namespace dolly::input
