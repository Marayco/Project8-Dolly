#include "plugin/pipe.h"

#include <windows.h>

#include <thread>

namespace dolly::pipe {
void Start(Handler handler) {
  std::thread([handler = std::move(handler)] {
    for (;;) {
      const HANDLE pipe = CreateNamedPipeW(L"\\\\.\\pipe\\Project8Dolly", PIPE_ACCESS_DUPLEX,
                                           PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 1 << 20, 1 << 16, 0, nullptr);
      if (pipe == INVALID_HANDLE_VALUE) return;
      if (ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED) {
        std::string line(1 << 16, '\0');
        DWORD got = 0;
        while (ReadFile(pipe, line.data(), static_cast<DWORD>(line.size()), &got, nullptr) && got) {
          const std::string reply = handler(line.substr(0, got)) + "\n";
          DWORD put = 0;
          if (!WriteFile(pipe, reply.data(), static_cast<DWORD>(reply.size()), &put, nullptr)) break;
        }
        FlushFileBuffers(pipe);
      }
      DisconnectNamedPipe(pipe);
      CloseHandle(pipe);
    }
  }).detach();
}
}  // namespace dolly::pipe
