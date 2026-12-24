// Dolly's in-game half. Stage 0: attach to the title, prove the addresses, and log what it found.
#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <filesystem>

#include "core/build_check.h"
#include "kinhook/kinhook.hpp"
#include "plugin/guest.h"

namespace {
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

kinhook::hooks::IatHook g_thread_hook;
std::atomic<void*> g_seen_thread{nullptr};

void* ThreadStateGet() {
  void* thread = dolly::guest::CurrentThread();
  if (thread) g_seen_thread.store(thread, std::memory_order_relaxed);
  return thread;
}

DWORD WINAPI Main(void* self) {
  wchar_t path[MAX_PATH];
  GetModuleFileNameW(static_cast<HMODULE>(self), path, MAX_PATH);
  _wfopen_s(&g_log, std::filesystem::path(path).replace_filename(L"dolly.log").c_str(), L"w");
  GetModuleFileNameW(nullptr, path, MAX_PATH);
  if (const std::string problem = dolly::BuildProblem(std::filesystem::path(path).parent_path()); !problem.empty()) {
    Log("refused: %s", problem.c_str());
    return 1;
  }
  if (!dolly::guest::Bind()) {
    Log("refused: a runtime export is missing");
    return 1;
  }
  kinhook::hooks::IatHookConfig config;
  config.name = "ThreadState::Get";
  config.import_dll = "rexkernel.dll";
  config.import_function = "?Get@ThreadState@kernel@rex@@SAPEAV123@XZ";
  config.detour = reinterpret_cast<uintptr_t>(&ThreadStateGet);
  config.owner = {0xD0117, 1};
  if (!g_thread_hook.Install(config).ok()) {
    Log("refused: the import hook did not install");
    return 1;
  }
  for (int i = 0; i < 600 && !dolly::guest::Attached(); ++i) {
    dolly::guest::Attach(g_seen_thread.load());
    Sleep(50);
  }
  Log("import hook removed: %d", g_thread_hook.Remove().ok());
  if (!dolly::guest::Attached()) {
    Log("refused: the title never started");
    return 1;
  }
  const auto commands = dolly::guest::ScriptCommands();
  Log("attached, %zu script commands", commands.size());
  for (const auto& c : commands) Log("cmd %08X %d %s", c.handler, dolly::guest::Find(c.handler) != nullptr, c.name.c_str());
  for (std::uint32_t a : {0x822EFC88u, 0x82323EC0u, 0x822DF688u, 0x82397698u}) Log("fn %08X -> %p", a, reinterpret_cast<void*>(dolly::guest::Find(a)));
  return 0;
}
}  // namespace

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, void*) {
  if (reason == DLL_PROCESS_ATTACH) {
    DisableThreadLibraryCalls(self);
    if (HANDLE t = CreateThread(nullptr, 0, Main, self, 0, nullptr)) CloseHandle(t);
  }
  return TRUE;
}
