#include "plugin/window.h"

#include "plugin/exporter.h"

#include <windows.h>
#include <windowsx.h>

#include <algorithm>
#include <atomic>
#include <mutex>

#include "core/keymap.h"

namespace dolly::window {
namespace {
HWND g_window = nullptr;
WNDPROC g_original = nullptr;
UINT g_wake = 0;  // tells the window's thread that the mode changed
std::recursive_mutex g_lock;  // guards everything below; Windows calls back into Procedure from SetCapture
Input g_input;
Mode g_mode;
bool g_looking = false;
bool g_ports = false;  // one of the port's own menus may be open and need the pointer
POINT g_anchor{};  // where the pointer is held while looking, in window pixels
POINT g_before{};  // where it was on the screen before that
bool g_taken[256] = {};  // keys whose first press Dolly took
unsigned g_buttons = 0;  // mouse buttons whose press Dolly took
std::atomic<int> g_inside{0};
std::atomic<WNDPROC>* g_door = nullptr;
WNDPROC g_entry = nullptr;
std::atomic<int> g_pointer{0};

std::uint8_t g_hotkeys[256] = {};
// The port's own keys keep working under the menu. Windows keeps its own too.
bool IsPorts(WPARAM key) { return GameKeeps(static_cast<int>(key)) || key == VK_LWIN || key == VK_RWIN; }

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

// Only Dolly's menu needs the pointer; without it, it would sit in the picture until the mouse moves. Needs the lock.
bool Hidden(HWND window) { return g_looking || (!g_mode.menu && !g_ports && GetFocus() == window); }
void UpdatePointer(HWND window) {
  if (Hidden(window)) SetCursor(nullptr);
  else if (g_mode.menu) ShowPointer();
}

void Push(Event e);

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
    UpdatePointer(window);
  }
  return true;
}

void Push(Event e) {
  e.ctrl = g_input.held[VK_CONTROL], e.shift = g_input.held[VK_SHIFT], e.alt = g_input.held[VK_MENU];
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
    // Windows would not ask for the pointer again before the mouse moves.
    if (g_mode.menu) g_ports = false;
    if (!UpdateLook(window)) UpdatePointer(window);
    return true;
  }
  switch (message) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
    case WM_KEYUP:
    case WM_SYSKEYUP: {
      const bool down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
      if (w > 255) return false;
      if (down && !g_mode.menu && GameKeeps(static_cast<int>(w))) g_ports = true;
      const bool system = message == WM_SYSKEYDOWN && (w == VK_F4 || w == VK_RETURN || w == VK_TAB || w == VK_ESCAPE);  // with Alt
      if (w == VK_CONTROL || w == VK_SHIFT || w == VK_MENU) g_input.held[w] = down;  // also with Dolly closed, for what is pressed with them
      const int with = (g_input.held[VK_CONTROL] ? 1 : 0) + (g_input.held[VK_SHIFT] ? 2 : 0) + (g_input.held[VK_MENU] ? 4 : 0);
      const bool hotkey = (g_hotkeys[w] >> with & 1) && !system;
      if (hotkey || (ours && !system) || !down) {
        Event e{Event::kKey};
        e.down = down;
        e.repeat = down && (l & (1 << 30));
        e.code = static_cast<std::uint32_t>(w);
        g_input.held[w] = down;
        Push(e);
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
    case WM_SYSCHAR: return ours;  // Alt is a key like any other while flying, and must not open the window's menu
    case WM_SYSCOMMAND: return ours && (w & 0xFFF0) == SC_KEYMENU;
    case WM_MOUSEMOVE: {
      if (UpdateLook(window)) return true;
      const POINT at{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
      if (g_looking) {
        if (at.x != g_anchor.x || at.y != g_anchor.y) {
          g_input.look_x += static_cast<float>(at.x - g_anchor.x);
          g_input.look_y += static_cast<float>(at.y - g_anchor.y);
          HoldPointer(window, at);
          SetCursor(nullptr);  // with a button held, Windows never asks what it should look like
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
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: case WM_MBUTTONUP:
    case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK: case WM_XBUTTONUP: {
      Event e{Event::kButton};
      e.code = message <= WM_LBUTTONDBLCLK ? 0 : message <= WM_RBUTTONDBLCLK ? 1 : message <= WM_MBUTTONDBLCLK ? 2 : GET_XBUTTON_WPARAM(w) == XBUTTON1 ? 3 : 4;
      e.down = message != WM_LBUTTONUP && message != WM_RBUTTONUP && message != WM_MBUTTONUP && message != WM_XBUTTONUP;
      const unsigned bit = 1u << e.code;
      if (e.down ? !ours : !(g_buttons & bit)) return false;
      if (e.code >= 2) g_input.held[VK_MBUTTON + e.code - 2] = e.down;
      Push(e);
      // Held buttons keep reporting outside the window, and their release is Dolly's even when the menu has closed since.
      if (e.down) g_buttons |= bit, SetCapture(window);
      else if (!(g_buttons &= ~bit)) ReleaseCapture();
      // The game never saw the press. Told of the release alone, it shows its own pointer.
      UpdatePointer(window);
      return true;
    }
    case WM_MOUSEWHEEL: {
      if (!ours) return false;
      Event e{Event::kWheel};
      e.y = GET_WHEEL_DELTA_WPARAM(w) / static_cast<float>(WHEEL_DELTA);
      Push(e);
      return true;
    }
    case WM_SETCURSOR:
      if (LOWORD(l) != HTCLIENT || !(g_mode.menu || Hidden(window))) return false;
      UpdatePointer(window);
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

// The game's window belongs to SDL, which has to know about the change, on the window's own thread.
void SwitchFullScreen() {
  const HMODULE sdl = GetModuleHandleW(L"SDL3.dll");
  if (!sdl) return;
  const auto windows = reinterpret_cast<void** (*)(int*)>(GetProcAddress(sdl, "SDL_GetWindows"));
  const auto flags = reinterpret_cast<std::uint64_t (*)(void*)>(GetProcAddress(sdl, "SDL_GetWindowFlags"));
  const auto set = reinterpret_cast<bool (*)(void*, bool)>(GetProcAddress(sdl, "SDL_SetWindowFullscreen"));
  const auto release = reinterpret_cast<void (*)(void*)>(GetProcAddress(sdl, "SDL_free"));
  if (!windows || !flags || !set || !release) return;
  int count = 0;
  void** all = windows(&count);
  if (!all) return;
  if (count > 0) set(all[0], !(flags(all[0]) & 1));  // SDL_WINDOW_FULLSCREEN
  release(all);
}

LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
  struct Inside {
    Inside() { ++g_inside; }
    ~Inside() { --g_inside; }
  } inside;
  if (message == g_wake && w == 1) return SwitchFullScreen(), 0;
  if (message == WM_CLOSE || message == WM_DESTROY) exporter::Closing();
  if (Handle(window, message, w, l)) return message == WM_SETCURSOR ? TRUE : 0;
  return CallWindowProcW(g_original, window, message, w, l);
}

// Which program's code an address is, for the log.
std::string Owner(WNDPROC code) {
  HMODULE module = nullptr;
  char name[MAX_PATH] = "";
  if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<const char*>(code), &module)) GetModuleFileNameA(module, name, MAX_PATH);
  const std::string path = name;
  return path.empty() ? "unknown code" : path.substr(path.find_last_of('\\') + 1);
}

BOOL CALLBACK FindWindowOf(HWND window, LPARAM out) {
  DWORD pid = 0;
  GetWindowThreadProcessId(window, &pid);
  RECT r{};
  // Minimised it has no size, and is the game's window all the same.
  if (pid != GetCurrentProcessId() || !IsWindowVisible(window) || (!IsIconic(window) && (!GetClientRect(window, &r) || r.right < 200))) return TRUE;
  *reinterpret_cast<HWND*>(out) = window;
  return FALSE;
}
}  // namespace

// The window points at a few bytes that outlive Dolly and jump on through g_door[0]. Another program that takes the
// window over afterwards keeps calling them, so they are never freed; leaving only sends them past Dolly.
WNDPROC MakeDoor(WNDPROC to, std::atomic<WNDPROC>*& door) {
  constexpr std::uint8_t kJump[] = {0xFF, 0x25, 0xFA, 0x0F, 0x00, 0x00};  // jmp [start of the next page]
  auto* page = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 8192, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
  if (!page) return nullptr;
  std::copy(std::begin(kJump), std::end(kJump), page);
  door = reinterpret_cast<std::atomic<WNDPROC>*>(page + 4096);
  *door = to;
  DWORD old;
  if (!VirtualProtect(page, 4096, PAGE_EXECUTE_READ, &old)) return nullptr;
  FlushInstructionCache(GetCurrentProcess(), page, 4096);
  return reinterpret_cast<WNDPROC>(page);
}

bool Install() {
  if (g_original) return true;  // Dolly tries again while the game is starting
  EnumWindows(FindWindowOf, reinterpret_cast<LPARAM>(&g_window));
  g_wake = RegisterWindowMessageW(L"Project8Dolly.Mode");
  if (!g_window || !g_wake) return false;
  g_original = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(g_window, GWLP_WNDPROC));
  if (!g_entry) g_entry = MakeDoor(Procedure, g_door);
  if (!g_original || !g_entry) return g_original = nullptr, false;
  return SetWindowLongPtrW(g_window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_entry)) != 0;
}

#ifdef DOLLY_DEV
// Stands in for another program that takes the window over after Dolly and never lets go.
bool Cover() {
  std::atomic<WNDPROC>* door = nullptr;
  const WNDPROC cover = MakeDoor(reinterpret_cast<WNDPROC>(GetWindowLongPtrW(g_window, GWLP_WNDPROC)), door);
  return cover && SetWindowLongPtrW(g_window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(cover));
}
#endif

std::string Remove() {
  if (!g_window || !g_door || !IsWindow(g_window)) return "gone";
  const auto top = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(g_window, GWLP_WNDPROC));
  if (top == g_entry) SetWindowLongPtrW(g_window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_original));
  *g_door = g_original;
  SendMessageW(g_window, WM_NULL, 0, 0);
  while (g_inside) Sleep(10);  // moving the window by its title bar keeps a call open until the user lets go
  g_window = nullptr;
  return top == g_entry ? "given back" : "passed on, " + Owner(top) + " came after Dolly";
}

void Set(const Mode& mode) {
  std::lock_guard lock(g_lock);
  if (g_mode.menu == mode.menu && g_mode.look == mode.look && g_mode.keys == mode.keys) return;
  if (g_mode.menu && !mode.menu) g_input.events.clear();
  g_mode = mode;
  PostMessageW(g_window, g_wake, 0, 0);
}

void SetHotkeys(const std::uint8_t (&keys)[256]) {
  std::lock_guard lock(g_lock);
  std::copy(std::begin(keys), std::end(keys), g_hotkeys);
}
void ToggleFullScreen() { PostMessageW(g_window, g_wake, 1, 0); }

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
void Turn(int x, int y) {
  std::lock_guard lock(g_lock);
  if (g_looking) g_input.look_x += x, g_input.look_y += y;
}
void Post(std::uint32_t message, std::uintptr_t w, std::intptr_t l) { PostMessageW(g_window, message, w, l); }
#endif
}  // namespace dolly::window
