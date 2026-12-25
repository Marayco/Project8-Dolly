// Loads dolly.dll into a running copy of the supported game.
#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <vector>

#include "core/build_check.h"

namespace {
bool g_dialogs = false;  // started by a double-click or a shortcut: problems go into a message box

int Fail(const std::string& text) {
  if (g_dialogs) MessageBoxA(nullptr, text.c_str(), "Project 8 Dolly", MB_ICONWARNING | MB_SETFOREGROUND);
  else std::fprintf(stderr, "%s\n", text.c_str());
  return 1;
}

std::vector<DWORD> Running(std::initializer_list<const wchar_t*> names) {
  std::vector<DWORD> pids;
  const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  PROCESSENTRY32W e{sizeof e};
  for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e))
    for (const wchar_t* name : names)
      if (!_wcsicmp(e.szExeFile, name)) pids.push_back(e.th32ProcessID);
  CloseHandle(snap);
  return pids;
}
constexpr wchar_t kGame[] = L"thps_p8.exe";

// "Project8Dolly.exe do <command>" sends one command to a loaded Dolly and prints the reply.
int Send(DWORD pid, int argc, wchar_t** argv) {
  std::string line;
  for (int i = 0; i < argc; ++i) {
    char word[1024];
    if (!WideCharToMultiByte(CP_ACP, 0, argv[i], -1, word, sizeof word, nullptr, nullptr)) return Fail("That command is too long.");
    line += std::string(i ? " " : "") + word;
  }
  std::string reply(1 << 20, '\0');
  DWORD got = 0;
  const std::wstring pipe = L"\\\\.\\pipe\\Project8Dolly-" + std::to_wstring(pid);
  if (!CallNamedPipeW(pipe.c_str(), line.data(), static_cast<DWORD>(line.size()), reply.data(), static_cast<DWORD>(reply.size()), &got, 5000))
    return Fail("Dolly is not loaded in that game.");
  std::fwrite(reply.data(), 1, got, stdout);
  return reply.rfind("error", 0) == 0;
}

bool Answers(DWORD pid) {
  return WaitNamedPipeW((L"\\\\.\\pipe\\Project8Dolly-" + std::to_wstring(pid)).c_str(), 1) || GetLastError() != ERROR_FILE_NOT_FOUND;
}

bool Holds(DWORD pid) {
  const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
  if (snap == INVALID_HANDLE_VALUE) return false;
  MODULEENTRY32W e{sizeof e};
  bool found = false;
  for (BOOL ok = Module32FirstW(snap, &e); ok && !found; ok = Module32NextW(snap, &e)) found = !_wcsicmp(e.szModule, L"dolly.dll");
  CloseHandle(snap);
  return found;
}

int Load(DWORD pid) {
  // Loading it again would only count it twice and keep it from ever leaving.
  if (Answers(pid)) return Fail("Dolly is already in that game. Press F8 there.");
  for (int i = 0; i < 40 && Holds(pid); ++i) Sleep(100);  // one that is just leaving
  if (Holds(pid)) return Fail("Dolly is still starting in that game, or an earlier one could not leave it. Wait a moment, or restart the game.");
  wchar_t self[MAX_PATH];
  GetModuleFileNameW(nullptr, self, MAX_PATH);
  const std::wstring dll = std::filesystem::path(self).replace_filename(L"dolly.dll").wstring();
  if (!std::filesystem::exists(dll)) return Fail("dolly.dll is missing from this folder.");
  const HANDLE game = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ | SYNCHRONIZE, FALSE, pid);
  if (!game && GetLastError() == ERROR_ACCESS_DENIED) return Fail("Windows does not let Dolly into the game. It probably runs as administrator: start it normally, or start Dolly as administrator too.");
  if (!game) return Fail("Dolly could not open the game.");
  wchar_t exe[MAX_PATH];
  DWORD length = MAX_PATH;
  if (!QueryFullProcessImageNameW(game, 0, exe, &length)) return Fail("Dolly could not find the game folder.");
  if (const std::string problem = dolly::BuildProblem(std::filesystem::path(exe).parent_path()); !problem.empty()) return Fail(problem);
  const std::filesystem::path log = std::filesystem::path(self).replace_filename(L"dolly.log");
  std::error_code ignored;
  std::filesystem::remove(log, ignored);  // of an earlier game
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
  CloseHandle(thread);
  if (!finished || !module) return CloseHandle(game), Fail("The game did not load dolly.dll.");
  // Dolly looks around in the game before it says yes or no, and waits for a game that is still starting.
  std::string no;
  for (int i = 0; i < 1800 && no.empty() && !Answers(pid) && WaitForSingleObject(game, 100) == WAIT_TIMEOUT; ++i) {
    std::ifstream in(log);
    for (std::string line; std::getline(in, line);)
      if (line.starts_with("refused: ")) no = line.substr(9);
    if (i == 30) std::puts("Waiting for the game...");
  }
  CloseHandle(game);
  return no.empty() ? 0 : Fail("Dolly could not start in this game: " + no);
}

// "Project8Dolly.exe --game <folder>": starts the game through the port's own launcher and joins it, then leaves with the last one.
int Play(const std::filesystem::path& folder) {
  g_dialogs = true;
  FreeConsole();
  if (!CreateMutexW(nullptr, TRUE, L"Project8Dolly-Play") || GetLastError() == ERROR_ALREADY_EXISTS) return 0;  // already waiting
  if (const std::string problem = dolly::BuildProblem(folder); !problem.empty()) return Fail(problem);
  std::vector<DWORD> joined;
  if (Running({kGame}).empty()) {
    std::wstring line = L"\"" + (folder / L"thps_p8_gui.exe").wstring() + L"\" --play";
    STARTUPINFOW start{sizeof start};
    PROCESS_INFORMATION made{};
    // Both of the port's launchers are console programs. They share this one, and nobody needs to see it.
    if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, folder.c_str(), &start, &made)) return Fail("The Project 8 launcher could not be started.");
    CloseHandle(made.hThread);
    CloseHandle(made.hProcess);
  }
  for (int quiet = 0; quiet < 20; Sleep(500)) {
    for (const DWORD pid : Running({kGame})) {
      if (std::find(joined.begin(), joined.end(), pid) != joined.end()) continue;
      joined.push_back(pid);
      if (!Answers(pid)) Load(pid);
    }
    quiet = Running({kGame, L"thps_p8_gui.exe", L"thps_p8_launch.exe"}).empty() ? quiet + 1 : 0;
  }
  return 0;
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
  constexpr char kUse[] = "Use: Project8Dolly.exe [--pid <process id>] [do <command>]\n     Project8Dolly.exe --game <Project8Native folder>";
  --argc, ++argv;
  // Double-clicked: the console is its own and closes together with it.
  DWORD sharing[2];
  g_dialogs = !argc && GetConsoleProcessList(sharing, 2) == 1;
  if (argc && (!_wcsicmp(argv[0], L"--help") || !_wcsicmp(argv[0], L"-h") || !_wcsicmp(argv[0], L"/?"))) return std::puts(kUse), 0;
  if (argc == 2 && !_wcsicmp(argv[0], L"--game")) return Play(argv[1]);
  DWORD pid = 0;
  if (argc && !_wcsicmp(argv[0], L"--pid")) {
    wchar_t* end = nullptr;
    if (argc > 1) pid = wcstoul(argv[1], &end, 10);
    if (!pid || *end) return Fail(kUse);
    argc -= 2, argv += 2;
  } else {
    // Dolly never guesses between two games.
    const auto games = Running({kGame});
    if (games.empty()) return Fail("Start Project 8 first, then run Dolly.");
    if (games.size() > 1) return Fail("More than one copy of Project 8 is running. Close one, or name it with --pid.");
    pid = games[0];
  }
  if (argc > 1 && !_wcsicmp(argv[0], L"do")) return Send(pid, argc - 1, argv + 1);
  if (argc) return Fail(kUse);
  if (const int failed = Load(pid)) return failed;
  if (!Answers(pid)) return Fail("Dolly does not answer. dolly.log, next to dolly.dll, may say why.");
  std::puts("Dolly is loaded. Press F8 in the game.");
  return 0;
}
