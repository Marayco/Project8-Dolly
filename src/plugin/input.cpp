#include "plugin/input.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <mutex>

#include "kinhook/kinhook.hpp"
#include "plugin/guest.h"

namespace dolly::input {
namespace {
kinhook::hooks::IatHook g_hook;
guest::Func g_original = nullptr;
std::atomic<bool> g_keep{false};
std::atomic<bool> g_release{false};  // still hiding held buttons after the camera was switched off
std::mutex g_lock;
Pad g_pad;

float Stick(std::uint8_t hi, std::uint8_t lo) {
  const float v = static_cast<std::int16_t>(hi << 8 | lo) / 32767.f, dead = 0.18f;
  const float m = std::fabs(v);
  return m < dead ? 0.f : std::copysign(std::fmin((m - dead) / (1 - dead), 1.f), v);
}

// XamInputGetState(user, flags, XINPUT_STATE*): packet, buttons, triggers and sticks, big-endian.
void GetState(PPCContext& ctx, std::uint8_t* base) {
  const auto user = static_cast<std::uint32_t>(ctx.r3), state = static_cast<std::uint32_t>(ctx.Gpr(5));
  g_original(ctx, base);
  std::uint8_t raw[16];
  if (user != 0 || static_cast<std::uint32_t>(ctx.r3) != 0 || !state || !guest::Read(state, raw, sizeof raw)) return;
  Pad p;
  p.buttons = static_cast<std::uint16_t>(raw[4] << 8 | raw[5]);
  p.lt = raw[6] / 255.f;
  p.rt = raw[7] / 255.f;
  p.lx = Stick(raw[8], raw[9]);
  p.ly = Stick(raw[10], raw[11]);
  p.rx = Stick(raw[12], raw[13]);
  p.ry = Stick(raw[14], raw[15]);
  {
    std::lock_guard lock(g_lock);
    g_pad = p;
  }
  bool hide = g_keep;
  if (!hide && g_release) {
    hide = p.buttons != 0;  // a button held while leaving the camera must not reach the skater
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

void Remove() { (void)g_hook.Remove(); }

Pad Read() {
  std::lock_guard lock(g_lock);
  return g_pad;
}

void KeepFromGame(bool keep) {
  if (!keep && g_keep) g_release = true;
  g_keep = keep;
}
}  // namespace dolly::input
