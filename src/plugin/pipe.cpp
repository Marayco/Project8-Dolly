#include "plugin/pipe.h"

#include <windows.h>

#include <atomic>

namespace dolly::pipe {
namespace {
Handler g_handler;
HANDLE g_thread = nullptr;  // a plain handle: a C++ thread object would abort the game when it closes with Dolly loaded
std::atomic<bool> g_stop{false};
// One pipe per game, so a command can only reach the copy it was meant for.
std::wstring Name() { return L"\\\\.\\pipe\\Project8Dolly-" + std::to_wstring(GetCurrentProcessId()); }

DWORD WINAPI Serve(void*) {
  while (!g_stop) {
    const HANDLE pipe = CreateNamedPipeW(Name().c_str(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                                         1 << 20, 1 << 16, 0, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) return 1;
    if (ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED) {
      std::string line(1 << 16, '\0');
      DWORD got = 0;
      while (!g_stop && ReadFile(pipe, line.data(), static_cast<DWORD>(line.size()), &got, nullptr) && got) {
        const std::string reply = g_handler(line.substr(0, got)) + "\n";
        DWORD put = 0;
        if (!WriteFile(pipe, reply.data(), static_cast<DWORD>(reply.size()), &put, nullptr)) break;
      }
      FlushFileBuffers(pipe);
    }
    DisconnectNamedPipe(pipe);
    CloseHandle(pipe);
  }
  return 0;
}
}  // namespace

void Start(Handler handler) {
  g_stop = false;
  g_handler = std::move(handler);
  g_thread = CreateThread(nullptr, 0, Serve, nullptr, 0, nullptr);
}

void Stop() {
  if (!g_thread) return;
  g_stop = true;
  // The thread may be waiting for a client, so be one.
  while (WaitForSingleObject(g_thread, 50) == WAIT_TIMEOUT) {
    CancelSynchronousIo(g_thread);
    const HANDLE self = CreateFileW(Name().c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (self != INVALID_HANDLE_VALUE) CloseHandle(self);
  }
  CloseHandle(g_thread);
  g_thread = nullptr;
}
}  // namespace dolly::pipe
