#include "plugin/window.h"

#include <windows.h>
#include <windowsx.h>

#include <algorithm>
#include <atomic>
#include <mutex>

namespace dolly::window {
namespace {
HWND g_window = nullptr;
WNDPROC g_original = nullptr;
UINT g_wake = 0;  // tells the window's thread that the mode changed
std::recursive_mutex g_lock;  // guards everything below; Windows calls back into Procedure from SetCapture
Input g_input;
Mode g_mode;
bool g_looking = false;
POINT g_anchor{};  // where the pointer is held while looking, in window pixels
POINT g_before{};  // where it was on the screen before that
bool g_taken[256] = {};  // keys whose first press Dolly took
unsigned g_buttons = 0;  // mouse buttons whose press Dolly took
std::atomic<int> g_inside{0};
std::atomic<int> g_pointer{0};

// The keys Dolly owns at all times.
bool IsHotkey(WPARAM key) { return key == VK_F2 || key == VK_F6 || key == VK_F8 || key == VK_F11 || key == VK_F12; }
// The port's own keys keep working under the menu. Windows keeps its own too.
bool IsPorts(WPARAM key) { return key == VK_F1 || key == VK_F3 || key == VK_F4 || key == VK_F5 || key == VK_F7 || key == VK_F9 || key == VK_F10 || key == VK_LWIN || key == VK_RWIN; }

// Puts the pointer back in the middle. Where it really ended up is what the next move counts from: display scaling can put it
// a pixel off, and Windows can refuse.
void HoldPointer(HWND window, POINT now) {
  RECT r;
  GetClientRect(window, &r);
  POINT at{r.right / 2, r.bottom / 2};  // near an edge, a fast move would leave the window
  ClientToScreen(window, &at);
  g_anchor = now;
  if (SetCursorPos(at.x, at.y) && GetCursorPos(&at) && ScreenToClient(window, &at)) g_anchor = at;
}

void ShowPointer() {
  LPCWSTR shape = IDC_ARROW;
  switch (g_pointer) {  // ImGuiMouseCursor
    case 1: shape = IDC_IBEAM; break;
    case 2: shape = IDC_SIZEALL; break;
    case 3: shape = IDC_SIZENS; break;
    case 4: shape = IDC_SIZEWE; break;
    case 5: shape = IDC_SIZENESW; break;
    case 6: shape = IDC_SIZENWSE; break;
    case 7: shape = IDC_HAND; break;
  }
  SetCursor(LoadCursorW(nullptr, shape));
}

void Push(const Event& e);

// Starts and ends looking on the window's own thread, where the pointer may be hidden. True when it changed. Needs the lock.
bool UpdateLook(HWND window) {
  const bool look = g_mode.look && GetFocus() == window;
  if (look == g_looking) return false;
  g_looking = look;
  if (look) {
    GetCursorPos(&g_before);
    POINT now = g_before;
    ScreenToClient(window, &now);
    HoldPointer(window, now);
    SetCursor(nullptr);
    Push({Event::kAway});
  } else {
    // Back to where it was, or into the picture when the menu needs it there.
    POINT at = g_before;
    RECT r;
    ScreenToClient(window, &at);
    GetClientRect(window, &r);
    if (g_mode.menu && !PtInRect(&r, at)) {
      g_before = {r.right / 2, r.bottom / 2};
      ClientToScreen(window, &g_before);
    }
    SetCursorPos(g_before.x, g_before.y);
    ShowPointer();
  }
  return true;
}

void Push(const Event& e) {
  // Only the newest of a run of moves matters, and a game that is loading must not fill the queue with them.
  if (!g_input.events.empty() && e.type == Event::kMouse && g_input.events.back().type == Event::kMouse) {
    g_input.events.back() = e;
    return;
  }
  if (g_input.events.size() < 4096) g_input.events.push_back(e);
}

// True when the message is Dolly's and the game should not see it.
bool Handle(HWND window, UINT message, WPARAM w, LPARAM l) {
  std::lock_guard lock(g_lock);
  const bool ours = g_mode.menu || g_mode.keys;
  if (message == g_wake) {
    UpdateLook(window);
    return true;
  }
  switch (message) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
    case WM_KEYUP:
    case WM_SYSKEYUP: {
      const bool down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
      if (w > 255) return false;
      const bool hotkey = IsHotkey(w);
      const bool system = message == WM_SYSKEYDOWN && w != VK_F10 && w != VK_MENU;  // Alt+Tab, Alt+F4, Alt+Enter
      if (hotkey || (ours && !system) || !down) {
        Event e{Event::kKey};
        e.down = down;
        e.repeat = down && (l & (1 << 30));
        e.code = static_cast<std::uint32_t>(w);
        Push(e);
        g_input.held[w] = down;
      }
      // The game always learns that a key went up, so nothing stays held when the menu opens.
      // Alt goes through too, or Alt+F4 would stop working.
      if (down && (l & (1 << 30)) && g_taken[w]) return true;  // still the press that Dolly took
      return g_taken[w] = down && (hotkey || (ours && !system && !IsPorts(w) && w != VK_MENU));
    }
    case WM_CHAR:
      if (!g_mode.menu) return ours || g_taken[VkKeyScanW(static_cast<wchar_t>(w)) & 255];
      {
        Event e{Event::kChar};
        e.code = static_cast<std::uint32_t>(w);
        Push(e);
      }
      return true;
    case WM_MOUSEMOVE: {
      if (UpdateLook(window)) return true;
      const POINT at{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
      if (g_looking) {
        if (at.x != g_anchor.x || at.y != g_anchor.y) {
          g_input.look_x += static_cast<float>(at.x - g_anchor.x);
          g_input.look_y += static_cast<float>(at.y - g_anchor.y);
          HoldPointer(window, at);
        }
        return true;
      }
      if (g_mode.menu) {
        Event e{Event::kMouse};
        e.x = static_cast<float>(at.x);
        e.y = static_cast<float>(at.y);
        Push(e);
      }
      return g_mode.menu;
    }
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_LBUTTONUP:
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: case WM_RBUTTONUP:
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: case WM_MBUTTONUP: {
      Event e{Event::kButton};
      e.code = message <= WM_LBUTTONDBLCLK ? 0 : message <= WM_RBUTTONDBLCLK ? 1 : 2;
      e.down = message != WM_LBUTTONUP && message != WM_RBUTTONUP && message != WM_MBUTTONUP;
      const unsigned bit = 1u << e.code;
      if (e.down ? !ours : !(g_buttons & bit)) return false;
      Push(e);
      // Held buttons keep reporting outside the window, and their release is Dolly's even when the menu has closed since.
      if (e.down) g_buttons |= bit, SetCapture(window);
      else if (!(g_buttons &= ~bit)) ReleaseCapture();
      return e.down;
    }
    case WM_MOUSEWHEEL: {
      if (!ours) return false;
      Event e{Event::kWheel};
      e.y = GET_WHEEL_DELTA_WPARAM(w) / static_cast<float>(WHEEL_DELTA);
      Push(e);
      return true;
    }
    case WM_SETCURSOR:
      if (LOWORD(l) != HTCLIENT || !(g_mode.menu || g_looking)) return false;
      if (g_looking) SetCursor(nullptr);
      else ShowPointer();
      return true;
    case WM_KILLFOCUS:
      for (bool& held : g_input.held) held = false;
      Push({Event::kBlur});
      g_looking = false;
      g_buttons = 0;
      std::fill(std::begin(g_taken), std::end(g_taken), false);
      return false;
  }
  return false;
}

LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
  struct Inside {
    Inside() { ++g_inside; }
    ~Inside() { --g_inside; }
  } inside;
  if (Handle(window, message, w, l)) return message == WM_SETCURSOR ? TRUE : 0;
  return CallWindowProcW(g_original, window, message, w, l);
}

BOOL CALLBACK FindWindowOf(HWND window, LPARAM out) {
  DWORD pid = 0;
  GetWindowThreadProcessId(window, &pid);
  RECT r{};
  if (pid != GetCurrentProcessId() || !IsWindowVisible(window) || !GetClientRect(window, &r) || r.right < 200) return TRUE;
  *reinterpret_cast<HWND*>(out) = window;
  return FALSE;
}
}  // namespace

bool Install() {
  if (g_original) return true;  // Dolly tries again while the game is starting
  EnumWindows(FindWindowOf, reinterpret_cast<LPARAM>(&g_window));
  g_wake = RegisterWindowMessageW(L"Project8Dolly.Mode");
  if (!g_window || !g_wake) return false;
  g_original = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(g_window, GWLP_WNDPROC));
  return g_original && SetWindowLongPtrW(g_window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(Procedure));
}

bool Remove() {
  if (!g_window || !IsWindow(g_window)) return true;
  if (reinterpret_cast<WNDPROC>(GetWindowLongPtrW(g_window, GWLP_WNDPROC)) != Procedure) return false;
  SetWindowLongPtrW(g_window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_original));
  SendMessageW(g_window, WM_NULL, 0, 0);
  while (g_inside) Sleep(10);  // moving the window by its title bar keeps a call open until the user lets go
  g_window = nullptr;
  return true;
}

void Set(const Mode& mode) {
  std::lock_guard lock(g_lock);
  if (g_mode.menu == mode.menu && g_mode.look == mode.look && g_mode.keys == mode.keys) return;
  if (g_mode.menu && !mode.menu) g_input.events.clear();
  g_mode = mode;
  PostMessageW(g_window, g_wake, 0, 0);
}

void SetPointer(int cursor) { g_pointer = cursor; }

bool PointerLocked() {
  RECT held, window;
  return g_window && GetForegroundWindow() == g_window && GetClipCursor(&held) && GetClientRect(g_window, &window) && held.right - held.left < window.right / 2;
}
Input Take() {
  RECT r{};
  GetClientRect(g_window, &r);
  std::lock_guard lock(g_lock);
  Input out = std::move(g_input);
  g_input = {};
  std::copy(std::begin(out.held), std::end(out.held), g_input.held);
  out.width = static_cast<float>(r.right);
  out.height = static_cast<float>(r.bottom);
  return out;
}

#ifdef DOLLY_DEV
void Post(std::uint32_t message, std::uintptr_t w, std::intptr_t l) { PostMessageW(g_window, message, w, l); }
#endif
}  // namespace dolly::window
