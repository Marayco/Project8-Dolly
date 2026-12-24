#include "plugin/guest.h"

#include <windows.h>

#include <atomic>
#include <cstring>

namespace dolly::guest {
namespace {
using GetThreadFn = void* (*)();
using MemberFn = void* (*)(void*);
using GetFunctionFn = Func (*)(void*, std::uint32_t);
GetThreadFn g_get_thread = nullptr;
MemberFn g_get_runtime = nullptr, g_get_space = nullptr, g_get_dispatcher = nullptr, g_get_membase = nullptr;
GetFunctionFn g_get_function = nullptr;
std::atomic<void*> g_dispatcher{nullptr};
std::atomic<std::uint8_t*> g_base{nullptr};

// The retail script command table: {name, handler} pairs, big-endian.
constexpr std::uint32_t kScriptTable = 0x826D9C68;
constexpr std::uint32_t kRdataLo = 0x82000400, kRdataHi = 0x82000400 + 0x5FEDC;
constexpr std::uint32_t kCodeLo = 0x82090000, kCodeHi = 0x826CD284;

bool CopyGuarded(void* out, const void* in, std::size_t size) {
  __try {
    std::memcpy(out, in, size);
    return true;
  } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
    return false;
  }
}
}  // namespace

bool Bind() {
  const HMODULE k = GetModuleHandleW(L"rexkernel.dll");
  if (!k) return false;
  const auto get = [k](auto& slot, const char* name) {
    slot = reinterpret_cast<std::remove_reference_t<decltype(slot)>>(GetProcAddress(k, name));
    return slot != nullptr;
  };
  return get(g_get_thread, "?Get@ThreadState@kernel@rex@@SAPEAV123@XZ") &&
         get(g_get_runtime, "?GetRuntime@ThreadState@kernel@rex@@QEBAPEAVTitleRuntime@23@XZ") &&
         get(g_get_space, "?GetAddressSpace@ThreadState@kernel@rex@@QEBAPEAVGuestAddressSpace@23@XZ") &&
         get(g_get_dispatcher, "?GetFunctionDispatcher@kernel@rex@@YAAEAVFunctionDispatcher@12@AEAVTitleRuntime@12@@Z") &&
         get(g_get_membase, "?GetVirtualMembase@GuestAddressSpace@kernel@rex@@QEBAPEAEXZ") &&
         get(g_get_function, "?GetFunction@FunctionDispatcher@kernel@rex@@QEAAP6AXAEAUPPCContext@@PEAE@ZI@Z");
}

void* CurrentThread() { return g_get_thread ? g_get_thread() : nullptr; }

bool Attach(void* thread) {
  if (Attached()) return true;
  void* runtime = thread ? g_get_runtime(thread) : nullptr;
  void* space = thread ? g_get_space(thread) : nullptr;
  if (!runtime || !space) return false;
  auto* base = static_cast<std::uint8_t*>(g_get_membase(space));
  if (!base) return false;
  g_dispatcher = g_get_dispatcher(runtime);
  g_base = base;
  return true;
}

bool Attached() { return g_base.load() != nullptr; }

Func Find(std::uint32_t address) {
  void* d = g_dispatcher;
  return d ? g_get_function(d, address) : nullptr;
}

bool Read(std::uint32_t address, void* out, std::size_t size) {
  const std::uint8_t* base = g_base;
  return base && address && CopyGuarded(out, base + address, size);
}

bool ReadU32(std::uint32_t address, std::uint32_t& out) {
  std::uint32_t raw;
  if (!Read(address, &raw, sizeof raw)) return false;
  out = _byteswap_ulong(raw);
  return true;
}

bool ReadFloat(std::uint32_t address, float& out) {
  std::uint32_t raw;
  if (!ReadU32(address, raw)) return false;
  std::memcpy(&out, &raw, sizeof out);
  return true;
}

bool Write(std::uint32_t address, const void* in, std::size_t size) {
  std::uint8_t* base = g_base;
  return base && address && CopyGuarded(base + address, in, size);
}

bool WriteU32(std::uint32_t address, std::uint32_t value) {
  value = _byteswap_ulong(value);
  return Write(address, &value, sizeof value);
}

bool WriteFloat(std::uint32_t address, float value) {
  std::uint32_t raw;
  std::memcpy(&raw, &value, sizeof raw);
  return WriteU32(address, raw);
}

bool ReadFloats(std::uint32_t address, float* out, int count) {
  if (!Read(address, out, sizeof(float) * count)) return false;
  auto* raw = reinterpret_cast<std::uint32_t*>(out);
  for (int i = 0; i < count; ++i) raw[i] = _byteswap_ulong(raw[i]);
  return true;
}

bool WriteFloats(std::uint32_t address, const float* in, int count) {
  std::vector<std::uint32_t> raw(count);
  std::memcpy(raw.data(), in, sizeof(float) * count);
  for (auto& v : raw) v = _byteswap_ulong(v);
  return Write(address, raw.data(), sizeof(float) * count);
}

Result Call(PPCContext& ctx, std::uint32_t function, std::initializer_list<std::uint32_t> args, double f1) {
  const Func target = Find(function);
  if (!target) return {};
  const PPCContext saved = ctx;
  // A frame of our own below the interrupted one, with the back chain the ABI asks for.
  const auto stack = static_cast<std::uint32_t>(ctx.r1), frame = (stack - 0x100) & ~15u;
  WriteU32(frame, stack);
  ctx.r1 = frame;
  ctx.lr = 0xBCBCBCBC;
  int n = 3;
  for (std::uint32_t a : args) ctx.Gpr(n++) = a;
  ctx.f[1] = f1;
  target(ctx, g_base);
  const Result result{static_cast<std::uint32_t>(ctx.r3), ctx.f[1]};
  const auto fpscr = ctx.fpscr;  // mirrors the host's rounding state, which the call may have changed
  ctx = saved;
  ctx.fpscr = fpscr;
  return result;
}

std::vector<Command> ScriptCommands() {
  std::vector<Command> list;
  for (std::uint32_t at = kScriptTable; list.size() < 4096; at += 8) {
    std::uint32_t name = 0, handler = 0;
    if (!ReadU32(at, name) || !ReadU32(at + 4, handler)) break;
    if (name < kRdataLo || name >= kRdataHi || handler < kCodeLo || handler >= kCodeHi) break;
    char text[97] = {};
    if (!Read(name, text, 96)) break;
    list.push_back({text, handler});
  }
  return list;
}
}  // namespace dolly::guest
