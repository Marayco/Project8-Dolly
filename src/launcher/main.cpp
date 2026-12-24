// Loads dolly.dll into a running copy of the supported game.
#include <windows.h>
#include <tlhelp32.h>

#include <cstdio>
#include <filesystem>
#include <string>

#include "core/build_check.h"

namespace {
DWORD FindGame() {
  DWORD pid = 0;
  const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  PROCESSENTRY32W e{sizeof e};
  for (BOOL ok = Process32FirstW(snap, &e); ok && !pid; ok = Process32NextW(snap, &e))
    if (!_wcsicmp(e.szExeFile, L"thps_p8.exe")) pid = e.th32ProcessID;
  CloseHandle(snap);
  return pid;
}
int Fail(const char* text) {
  std::fprintf(stderr, "%s\n", text);
  return 1;
}
}  // namespace

// "Project8Dolly.exe do <command>" sends one command to a loaded Dolly and prints the reply.
int Send(int argc, wchar_t** argv) {
  std::string line;
  for (int i = 2; i < argc; ++i) line += std::string(i > 2 ? " " : "") + std::filesystem::path(argv[i]).string();
  std::string reply(1 << 20, '\0');
  DWORD got = 0;
  if (!CallNamedPipeW(L"\\\\.\\pipe\\Project8Dolly", line.data(), static_cast<DWORD>(line.size()), reply.data(), static_cast<DWORD>(reply.size()), &got, 5000))
    return Fail("Dolly is not loaded in the game.");
  std::fwrite(reply.data(), 1, got, stdout);
  return reply.rfind("error", 0) == 0;
}

int wmain(int argc, wchar_t** argv) {
  if (argc > 2 && !_wcsicmp(argv[1], L"do")) return Send(argc, argv);
  wchar_t self[MAX_PATH];
  GetModuleFileNameW(nullptr, self, MAX_PATH);
  const std::wstring dll = std::filesystem::path(self).replace_filename(L"dolly.dll").wstring();
  if (!std::filesystem::exists(dll)) return Fail("dolly.dll is missing from this folder.");
  const DWORD pid = FindGame();
  if (!pid) return Fail("Start Project 8 first, then run Dolly.");
  const HANDLE game = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ, FALSE, pid);
  if (!game) return Fail("Dolly could not open the game.");
  wchar_t exe[MAX_PATH];
  DWORD length = MAX_PATH;
  if (!QueryFullProcessImageNameW(game, 0, exe, &length)) return Fail("Dolly could not find the game folder.");
  if (const std::string problem = dolly::BuildProblem(std::filesystem::path(exe).parent_path()); !problem.empty()) return Fail(problem.c_str());
  const SIZE_T bytes = (dll.size() + 1) * sizeof(wchar_t);
  void* remote = VirtualAllocEx(game, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  if (!remote || !WriteProcessMemory(game, remote, dll.c_str(), bytes, nullptr)) return Fail("Dolly could not write to the game.");
  const auto load = reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"));
  const HANDLE thread = CreateRemoteThread(game, nullptr, 0, load, remote, 0, nullptr);
  if (!thread) return Fail("Dolly could not start in the game.");
  const bool finished = WaitForSingleObject(thread, 10000) == WAIT_OBJECT_0;
  DWORD module = 0;
  GetExitCodeThread(thread, &module);
  if (finished) VirtualFreeEx(game, remote, 0, MEM_RELEASE);
  if (!finished || !module) return Fail("The game did not load dolly.dll.");
  std::puts("Dolly is loaded.");
  return 0;
}
