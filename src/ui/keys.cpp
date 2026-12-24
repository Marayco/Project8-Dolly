#include "ui/keys.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h"
#include "ui/rows.h"

namespace dolly::ui {
namespace {
std::filesystem::path g_file;
std::string g_listening;  // the binding that waits for a key
int g_slot = 0;
bool g_heard_nothing = false;  // the click that started it is still going on
ULONGLONG g_asked = 0;         // when "put all keys back" was first clicked

bool g_palette = false, g_palette_new = false;
char g_query[65] = "";
int g_row = 0;

void SaveKeys() {
  if (g_file.empty()) return;
  std::error_code error;
  std::filesystem::create_directories(g_file.parent_path(), error);
  std::filesystem::path part = g_file;
  part += L".part";
  {
    std::ofstream out(part, std::ios::binary | std::ios::trunc);
    out << Map().Save();
    out.flush();
    if (!out) return Say("The keys could not be saved.");
  }
  std::filesystem::rename(part, g_file, error);
  if (error) Say("The keys could not be saved.");
}
std::string Title(const std::string& id) {
  const KeyBinding* b = Map().Find(id);
  return b ? b->title : "";
}
std::string Lower(std::string_view text) {
  std::string out(text);
  for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return out;
}

void KeyRow(const KeyBinding& b) {
  ImGui::PushID(b.id);
  const bool waiting = g_listening == b.id;
  const Row r = Strip("row", waiting, false);
  Label(r, b.title, waiting ? kLight : kInk);
  if (waiting) Write(r.list, r.b.x - kInset * g, r.middle, kText * g, kLight, "Press a key", Align::Right);
  float right = r.b.x - 10 * g;
  for (int slot = 1; slot >= 0 && !waiting; --slot) {
    const std::string caps = Caps(b.chords[slot]);
    const float size = 21 * g, wide = std::max(52 * g, caps.empty() ? 0.f : Keys(r.list, 0, 0, size, caps, true) + 20 * g);
    ImGui::PushID(slot);
    const ImVec2 back = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos({right - wide, r.a.y});
    const bool pressed = ImGui::InvisibleButton("key", {wide, r.b.y - r.a.y});
    const bool over = ImGui::IsItemHovered(), clear = ImGui::IsItemClicked(1);
    ImGui::SetCursorScreenPos(back);
    ImGui::Dummy({});
    if (over) PaintLong(r.list, art::kSwatch, {right - wide, r.a.y + 2 * g}, {right, r.b.y - 2 * g}, kRed);
    if (!caps.empty()) Keys(r.list, right - wide / 2 - Keys(r.list, 0, 0, size, caps, true) / 2, r.middle, size, caps);
    else r.list->AddRectFilled({right - wide / 2 - 7 * g, r.middle - g}, {right - wide / 2 + 7 * g, r.middle + g}, ImGui::GetColorU32(over ? kLight : IM_COL32(0, 34, 46, 90)));
    if (pressed) g_listening = b.id, g_slot = slot, g_heard_nothing = true;
    if (clear && b.chords[slot].key) {
      if (Map().Clear(b.id, slot)) SaveKeys();
      else Say("Something has to open Dolly, so this key stays.");
    }
    ImGui::PopID();
    right -= wide + 6 * g;
  }
  ImGui::PopID();
}
}  // namespace

Keymap& Map() {
  static Keymap map;
  return map;
}

void LoadKeys(const std::filesystem::path& file) {
  g_file = file;
  std::ifstream in(file, std::ios::binary);
  std::ostringstream text;
  if (in) text << in.rdbuf();
  Map().Load(text.str());
}

std::string Caps(const Chord& chord) {
  std::string out;
  if (!chord.key) return out;
  Chord alone = chord;
  alone.ctrl = alone.shift = alone.alt = false;
  if (chord.ctrl) out += "CTRL ";
  if (chord.shift) out += "SHIFT ";
  if (chord.alt) out += "ALT ";
  std::string name = ChordText(alone);
  if (name == "Left") name = "<";
  else if (name == "Right") name = ">";
  for (char& c : name) c = c == ' ' ? '_' : c == '/' ? '\x02' : static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return out + name;
}
std::string Caps(std::string_view id) {
  const KeyBinding* b = Map().Find(id);
  return !b ? std::string() : Caps(b->chords[b->chords[0].key ? 0 : 1]);
}
std::string Word(std::string_view id) {
  const KeyBinding* b = Map().Find(id);
  const std::string text = b ? ChordText(b->chords[b->chords[0].key ? 0 : 1]) : "";
  return text.empty() ? "a key from SETTINGS" : text;
}

bool Listening() { return !g_listening.empty(); }
void StopListening() { g_listening.clear(); }
void Hear(const Chord& pressed) {
  const KeyBinding* b = Map().Find(g_listening);
  if (!b || pressed.key == VK_ESCAPE) return StopListening();
  const bool modifier = pressed.key == VK_CONTROL || pressed.key == VK_SHIFT || pressed.key == VK_MENU;
  if (modifier && !b->held) return;  // the key itself is still to come
  // For a key that is held, whatever else is down does not count.
  const Chord wanted = b->held ? Chord{pressed.key} : pressed;
  std::string taken;
  if (Map().Set(g_listening, g_slot, wanted, &taken)) {
    if (!taken.empty()) Say(ChordText(wanted) + " was the key for \"" + Title(taken) + "\", which has lost it.");
    SaveKeys();
  } else {
    Say(GameKeeps(wanted.key) ? "The game itself uses " + ChordText(wanted) + ". Try another key." : ChordText(wanted) + " cannot be used here. Try another key.");
    return;
  }
  StopListening();
}

void KeysList() {
  ui::Title("SETTINGS");
  // A click anywhere else means never mind.
  if (Listening() && ImGui::IsMouseClicked(0) && !g_heard_nothing) StopListening();
  if (!ImGui::IsMouseDown(0)) g_heard_nothing = false;
  Hint("Click a key to change it, then press the new one. A right click takes it away.");
  const struct {
    KeyScope scope;
    const char* name;
  } parts[] = {{KeyScope::Everywhere, "ANYWHERE"}, {KeyScope::Flight, "WHILE FLYING"}, {KeyScope::Editor, "IN THE MENU"}};
  for (const auto& part : parts) {
    Section(part.name);
    // By place, because a changed key does not move its row.
    for (std::size_t i = 0; i < Map().bindings().size(); ++i)
      if (const KeyBinding& b = Map().bindings()[i]; b.scope == part.scope) KeyRow(b);
  }
  Section("ALL KEYS");
  const bool sure = GetTickCount64() < g_asked + 4000;
  if (Action(sure ? "Click again to put every key back" : "Put every key back", kRust)) {
    if (!sure) g_asked = GetTickCount64();
    else if (GetTickCount64() > g_asked + 600) Map().ResetAll(), SaveKeys(), g_asked = 0, Say("Every key is back to normal.");
  }
}

void OpenPalette() {
  g_palette = g_palette_new = true;
  g_query[0] = 0;
  g_row = 0;
}
void ClosePalette() { g_palette = false; }
bool PaletteOpen() { return g_palette; }

void Palette(const Stage& s) {
  if (!g_palette) return;
  struct Found {
    const char *id, *title;
  };
  static const Found more[] = {{"loop", "Loop the take"}, {"hud", "Show or hide the game's HUD"}, {"tab-camera", "Camera settings"}, {"tab-path", "Camera path settings"},
                               {"quality", "Picture quality"}, {"look", "Turn the look on or off"}, {"tab-look", "Look: focus, colour and film"}, {"export", "Export a movie or pictures"},
                               {"tab-world", "Sun, fog and who is there"}, {"clear-path", "Remove every key from the path"}};
  std::vector<Found> found;
  const std::string query = Lower(g_query);
  const auto matches = [&](const char* title) {
    const std::string text = Lower(title);
    std::istringstream words(query);
    for (std::string w; words >> w;)
      if (text.find(w) == text.npos) return false;
    return true;
  };
  for (const KeyBinding& b : Map().bindings()) {
    const std::string_view id = b.id;
    // Said once, though two keys do it.
    if (!b.held && id != "palette" && id != "place-key" && id != "play" && id != "pointer" && matches(b.title)) found.push_back({b.id, b.title});
  }
  for (const Found& f : more)
    if (matches(f.title)) found.push_back(f);

  constexpr int kShown = 9;
  const ImVec2 screen = ImGui::GetIO().DisplaySize;
  const float width = 640 * g, edge = 16 * g;
  const ImVec2 at{std::round((screen.x - width) / 2), std::round(150 * g)}, size{width, (kRowHeight + kGap) * g * (kShown + 1) + 2 * edge + 14 * g};
  ImGui::SetNextWindowPos({0, 0});
  ImGui::SetNextWindowSize(screen);
  ImGui::SetNextWindowFocus();
  ImGui::Begin("palette", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground);
  ImDrawList* list = ImGui::GetWindowDrawList();
  list->AddRectFilled({0, 0}, screen, IM_COL32(0, 0, 0, 110));
  for (int i = 0; i < 2; ++i) Paint(list, art::kPanel, {at.x - 14 * g, at.y - 8 * g}, {at.x + size.x + 14 * g, at.y + size.y + 8 * g}, IM_COL32(158, 180, 224, 240));
  if (!g_palette_new && ImGui::IsMouseClicked(0) && !ImGui::IsMouseHoveringRect(at, {at.x + size.x, at.y + size.y}, false)) g_palette = false;
  ImGui::SetCursorScreenPos({at.x + edge, at.y + edge});
  ImGui::BeginChild("rows", {width - 2 * edge, size.y - 2 * edge}, 0, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PushClipRect({0, 0}, screen, false);
  {
    const Row r = Strip("query", false, false);
    const ImVec2 back = ImGui::GetCursorScreenPos();
    Label(r, "Search");
    const float from = r.a.x + 104 * g, to = r.b.x - kInset * g;
    Field(r, from, to);
    if (g_palette_new || !ImGui::IsAnyItemActive()) ImGui::SetKeyboardFocusHere();
    if (ImGui::InputText("##query", g_query, sizeof g_query)) g_row = 0;
    EndField(r, from, to, back);
    ImGui::Dummy({0, 14 * g});
  }
  const int count = static_cast<int>(found.size());
  if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) ++g_row;
  if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) --g_row;
  if (const float wheel = ImGui::GetIO().MouseWheel) g_row -= static_cast<int>(wheel);
  g_row = std::clamp(g_row, 0, std::max(count - 1, 0));
  const int first = std::clamp(g_row - kShown / 2, 0, std::max(count - kShown, 0));
  int chosen = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) ? g_row : -1;
  for (int i = first; i < std::min(count, first + kShown); ++i) {
    ImGui::PushID(found[i].id);
    const Row r = Strip("found", i == g_row);
    Label(r, found[i].title, i == g_row ? kLight : kInk);
    if (const std::string caps = Caps(found[i].id); !caps.empty()) Keys(r.list, r.b.x - kInset * g - Keys(r.list, 0, 0, 20 * g, caps, true), r.middle, 20 * g, caps);
    if (r.pressed) chosen = i;
    ImGui::PopID();
  }
  if (!count) Hint("Nothing here goes by that name.");
  ImGui::PopClipRect();
  ImGui::EndChild();
  ImGui::End();
  g_palette_new = false;
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) g_palette = false;
  if (chosen >= 0 && chosen < count) {
    g_palette = false;
    Do(s, found[chosen].id);
  }
}
}  // namespace dolly::ui
