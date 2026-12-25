#include "core/keymap.h"

#include <algorithm>
#include <cctype>

namespace dolly {
namespace {
// Virtual-key codes as Windows numbers them. Letters and digits are their own ASCII codes.
enum : int {
  kLeftMouse = 1, kRightMouse = 2, kMiddle = 4, kMouse4 = 5, kMouse5 = 6, kTab = 9, kShift = 0x10, kCtrl = 0x11, kAlt = 0x12, kEscape = 0x1B, kSpace = 0x20,
  kEnd = 0x23, kHome = 0x24, kLeft = 0x25, kRight = 0x27, kDelete = 0x2E, kLeftWindows = 0x5B, kRightWindows = 0x5C, kNumpad0 = 0x60, kNumPlus = 0x6B, kNumMinus = 0x6D,
  kF1 = 0x70, kF24 = 0x87, kPlus = 0xBB, kComma = 0xBC, kMinus = 0xBD, kOpen = 0xDB, kClose = 0xDD
};
constexpr int F(int n) { return kF1 + n - 1; }
struct Name {
  int key;
  const char* text;
};
constexpr Name kNames[] = {
    {kMiddle, "Middle mouse"}, {kMouse4, "Mouse 4"}, {kMouse5, "Mouse 5"}, {8, "Backspace"}, {kTab, "Tab"}, {13, "Enter"}, {kShift, "Shift"}, {kCtrl, "Ctrl"}, {kAlt, "Alt"},
    {0x13, "Pause"}, {0x14, "Caps lock"}, {kSpace, "Space"}, {0x21, "Page up"}, {0x22, "Page down"}, {kEnd, "End"}, {kHome, "Home"}, {kLeft, "Left"}, {0x26, "Up"}, {kRight, "Right"},
    {0x28, "Down"}, {0x2D, "Insert"}, {kDelete, "Del"}, {0x6A, "Num *"}, {kNumPlus, "Num +"}, {kNumMinus, "Num -"}, {0x6E, "Num ."}, {0x6F, "Num /"}, {0xBA, ";"}, {kPlus, "+"},
    {kComma, ","}, {kMinus, "-"}, {0xBE, "."}, {0xBF, "/"}, {0xC0, "`"}, {kOpen, "["}, {0xDC, "\\"}, {kClose, "]"}, {0xDE, "'"}};

std::string KeyName(int key) {
  if ((key >= '0' && key <= '9') || (key >= 'A' && key <= 'Z')) return {static_cast<char>(key)};
  if (key >= kNumpad0 && key <= kNumpad0 + 9) return "Num " + std::to_string(key - kNumpad0);
  if (key >= kF1 && key <= kF24) return "F" + std::to_string(key - kF1 + 1);
  for (const Name& n : kNames)
    if (n.key == key) return n.text;
  return "Key " + std::to_string(key);
}

// Left and right Shift, Ctrl and Alt are one key each, and such a key does not count as held with itself.
Chord Plain(Chord c) {
  if (c.key == 0xA0 || c.key == 0xA1) c.key = kShift;
  if (c.key == 0xA2 || c.key == 0xA3) c.key = kCtrl;
  if (c.key == 0xA4 || c.key == 0xA5) c.key = kAlt;
  if (c.key == kShift) c.shift = false;
  if (c.key == kCtrl) c.ctrl = false;
  if (c.key == kAlt) c.alt = false;
  return c;
}
bool IsModifier(int key) { return key == kShift || key == kCtrl || key == kAlt; }
bool Meet(KeyScope a, KeyScope b) { return a == b || a == KeyScope::Everywhere || b == KeyScope::Everywhere; }

bool CanBind(const KeyBinding& b, const Chord& c) {
  if (c.key <= 0 || c.key > 255 || c.key == kEscape || c.key == kLeftMouse || c.key == kRightMouse || c.key == kLeftWindows || c.key == kRightWindows || GameKeeps(c.key)) return false;
  const bool with = c.ctrl || c.shift || c.alt;
  if (b.held) return !with;
  return !IsModifier(c.key) && !((with || b.always) && c.key <= kMouse5);
}

constexpr Chord With(int key, bool shift = false) { return {key, true, shift, false}; }
constexpr KeyBinding Everywhere(const char* id, const char* title, Chord a = {}, Chord b = {}, bool always = false) { return {id, title, KeyScope::Everywhere, false, always, {a, b}}; }
constexpr KeyBinding Hold(const char* id, const char* title, int a, int b = 0) { return {id, title, KeyScope::Flight, true, false, {{a}, {b}}}; }
constexpr KeyBinding Flight(const char* id, const char* title, int a, int b = 0) { return {id, title, KeyScope::Flight, false, false, {{a}, {b}}}; }
constexpr KeyBinding Editor(const char* id, const char* title, Chord a, Chord b = {}) { return {id, title, KeyScope::Editor, false, false, {a, b}}; }
}  // namespace

const std::vector<KeyBinding>& DefaultBindings() {
  static const std::vector<KeyBinding> all = {
      Everywhere("free-camera", "Open or close Dolly", {F(8)}, {F(2)}, true),
      Everywhere("record", "Record a take, or end it", {F(6)}, {}, true),
      Everywhere("cinematic", "Play the cinematic", {F(3)}, {}, true),
      Everywhere("stop", "Stop", {F(4)}, {}, true),
      Everywhere("discard", "Discard what was just recorded", {8}, {}, true),
      Everywhere("pause", "Play or pause", {'N'}),
      Everywhere("freeze", "Freeze the game"),
      Everywhere("pointer", "Keep the mouse on the camera", {kTab}),
      Everywhere("hide", "Hide everything", {'H'}),
      Everywhere("frame", "Export this frame", {'P'}),
      Everywhere("undo", "Undo", With('Z')),
      Everywhere("redo", "Redo", With('Y')),
      Hold("fly-forward", "Forward", 'W'),
      Hold("fly-back", "Back", 'S'),
      Hold("fly-left", "Left", 'A'),
      Hold("fly-right", "Right", 'D'),
      Hold("fly-up", "Up", kSpace, 'E'),
      Hold("fly-down", "Down", kCtrl, 'Q'),
      Hold("roll-left", "Roll left", 'Z'),
      Hold("roll-right", "Roll right", 'C'),
      Hold("fly-fast", "Four times faster", kShift),
      Hold("fly-slow", "Four times slower", kAlt),
      Flight("level", "Level the camera", 'R'),
      Flight("speed-up", "Raise the flying speed", kPlus, kNumPlus),
      Flight("speed-down", "Lower the flying speed", kMinus, kNumMinus),
      Flight("place-key", "Add a key", kMiddle),
      Flight("remove-key", "Remove the last key", 'L'),
      Flight("time-slower", "Slow the game down", kLeft),
      Flight("time-faster", "Speed the game up", kRight),
      Editor("play", "Play or pause", {kSpace}),
      Editor("step-back", "Back one frame", {kLeft}),
      Editor("step-forward", "On one frame", {kRight}),
      Editor("to-start", "To the start", {kHome}),
      Editor("to-end", "To the end", {kEnd}),
      Editor("prev-key", "To the key before", {kOpen}),
      Editor("next-key", "To the next key", {kClose}),
      Editor("zoom-in", "Zoom into the timeline", With(kPlus), With(kNumPlus)),
      Editor("zoom-out", "Zoom out of the timeline", With(kMinus), With(kNumMinus)),
      Editor("zoom-all", "The whole take on the timeline", With('0'), With(kNumpad0)),
      Editor("key", "Add a key", {'K'}),
      Editor("unkey", "Remove this key", {kDelete}),
      Editor("camera-view", "Path camera or your own", {'V'}),
      Editor("open-film", "Open", With('O')),
      Editor("save-film", "Save", With('S')),
      Editor("save-film-as", "Save under a new name", With('S', true)),
      Editor("palette", "Search", With('K')),
      Editor("settings", "Settings", With(kComma)),
      Editor("full-screen", "Full screen", {F(11)}),
  };
  return all;
}

std::string ChordText(const Chord& chord) {
  const Chord c = Plain(chord);
  if (c.key <= 0 || c.key > 255) return {};
  return std::string(c.ctrl ? "Ctrl+" : "") + (c.shift ? "Shift+" : "") + (c.alt ? "Alt+" : "") + KeyName(c.key);
}

bool ParseChord(std::string_view text, Chord& out) {
  const auto same = [](std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
  };
  Chord c;
  const auto take = [&](std::string_view word, bool& flag) {
    if (text.size() <= word.size() || !same(text.substr(0, word.size()), word)) return false;
    text.remove_prefix(word.size());
    return flag = true;
  };
  while (take("Ctrl+", c.ctrl) || take("Shift+", c.shift) || take("Alt+", c.alt)) {}
  if (text.empty()) return out = {}, !c.ctrl && !c.shift && !c.alt;
  for (int key = 1; key < 256; ++key)
    if (same(KeyName(key), text)) return c.key = key, out = Plain(c), true;
  return false;
}

bool FieldKeeps(const Chord& c) {
  if (c.key <= kMouse5 || (c.key >= kF1 && c.key <= kF24)) return false;
  if (!c.ctrl) return !c.alt;
  return !c.alt && (std::string_view("ACVXZY").find(static_cast<char>(c.key)) != std::string_view::npos || c.key == kLeft || c.key == kRight || c.key == kHome || c.key == kEnd ||
                    c.key == 8 || c.key == kDelete);
}
bool GameKeeps(int key) { return key == F(1) || key == F(5) || key == F(9) || key == F(10); }

KeyBinding* Keymap::Get(std::string_view id) {
  const auto it = std::find_if(bindings_.begin(), bindings_.end(), [&](const KeyBinding& b) { return b.id == id; });
  return it == bindings_.end() ? nullptr : &*it;
}
const KeyBinding* Keymap::Find(std::string_view id) const { return const_cast<Keymap*>(this)->Get(id); }

const KeyBinding* Keymap::Exact(const Chord& chord, KeyScope own) const {
  for (const KeyBinding& b : bindings_)
    if (!b.held && (b.scope == own || b.scope == KeyScope::Everywhere) && (b.chords[0] == chord || b.chords[1] == chord)) return &b;
  return nullptr;
}

bool Keymap::Flies(int key) const {
  return std::any_of(bindings_.begin(), bindings_.end(), [&](const KeyBinding& b) { return b.held && (b.chords[0].key == key || b.chords[1].key == key); });
}

const KeyBinding* Keymap::Press(const Chord& pressed, bool flying) const {
  Chord c = Plain(pressed);
  if (!c.key) return nullptr;
  const KeyScope own = flying ? KeyScope::Flight : KeyScope::Editor, other = flying ? KeyScope::Editor : KeyScope::Flight;
  const auto flies = [&](int key) { return Flies(key); };
  // While flying, Ctrl flies down and is no part of a chord: Ctrl and Z sink and roll. Only what works everywhere still is one.
  if (flying && c.ctrl && flies(kCtrl)) {
    if (const KeyBinding* b = Exact(c, own); b && b->always) return b;
    c.ctrl = false;
  }
  const auto find = [&]() -> const KeyBinding* {
    if (const KeyBinding* b = Exact(c, own)) return b;
    // The other mode's keys answer as well, as long as they mean nothing in this one.
    return flying && flies(c.key) ? nullptr : Exact(c, other);
  };
  if (const KeyBinding* b = find()) return b;
  // Shift and Alt fly the camera as well, so they may be down for that reason alone.
  if (!flies(c.key) && (c.shift || c.alt)) {
    if (flies(kShift)) c.shift = false;
    if (flies(kAlt)) c.alt = false;
    if (const KeyBinding* b = find()) return b;
  }
  // The + sign itself is typed with Shift.
  if (c.key == kPlus && c.shift) return c.shift = false, find();
  return nullptr;
}

bool Keymap::Held(std::string_view id, const bool (&down)[256], bool flying) const {
  const KeyBinding* b = Find(id);
  // Where Ctrl does not fly, it makes a chord of the other key also while flying.
  const auto chord = [&](int key) { return down[kCtrl] && !Flies(kCtrl) && Exact({key, true, down[kShift], down[kAlt]}, KeyScope::Flight); };
  return b && (flying || !down[kCtrl]) && std::any_of(std::begin(b->chords), std::end(b->chords), [&](const Chord& c) {
           return c.key && down[c.key & 255] && (flying ? !chord(c.key & 255) : !Exact(c, KeyScope::Editor));
         });
}

bool Keymap::Take(const KeyBinding& from, const Chord& chord, std::string* taken_from) {
  if (!chord.key) return true;
  // Something always opens Dolly, or nobody could change the keys back.
  for (const KeyBinding& b : bindings_)
    if (&b != &from && b.id == std::string_view("free-camera") && ((b.chords[0] == chord && !b.chords[1].key) || (b.chords[1] == chord && !b.chords[0].key))) return false;
  for (KeyBinding& b : bindings_)
    for (Chord& theirs : b.chords)
      if (&b != &from && theirs == chord && Meet(b.scope, from.scope)) {
        theirs = {};
        if (taken_from) *taken_from = b.id;
      }
  return true;
}

bool Keymap::Set(std::string_view id, int slot, const Chord& chord, std::string* taken_from) {
  if (taken_from) taken_from->clear();
  KeyBinding* b = Get(id);
  const Chord c = Plain(chord);
  if (!b || slot < 0 || slot > 1 || !CanBind(*b, c) || !Take(*b, c, taken_from)) return false;
  if (b->chords[1 - slot] == c) b->chords[1 - slot] = {};
  b->chords[slot] = c;
  ++revision_;
  return true;
}
bool Keymap::Clear(std::string_view id, int slot) {
  KeyBinding* b = Get(id);
  if (!b || slot < 0 || slot > 1 || (id == "free-camera" && !b->chords[1 - slot].key)) return false;
  b->chords[slot] = {};
  ++revision_;
  return true;
}
void Keymap::Reset(std::string_view id) {
  KeyBinding* b = Get(id);
  if (!b) return;
  const KeyBinding& usual = DefaultBindings()[static_cast<std::size_t>(b - bindings_.data())];
  for (int i = 0; i < 2; ++i) b->chords[i] = Take(*b, usual.chords[i], nullptr) ? usual.chords[i] : Chord{};
  ++revision_;
}
void Keymap::ResetAll() {
  bindings_ = DefaultBindings();
  ++revision_;
}
bool Keymap::IsDefault(std::string_view id) const {
  const KeyBinding* b = Find(id);
  if (!b) return false;
  const KeyBinding& usual = DefaultBindings()[static_cast<std::size_t>(b - bindings_.data())];
  return b->chords[0] == usual.chords[0] && b->chords[1] == usual.chords[1];
}

std::string Keymap::Save() const {
  std::string out;
  for (const KeyBinding& b : bindings_)
    if (!IsDefault(b.id)) out += std::string(b.id) + '\t' + ChordText(b.chords[0]) + '\t' + ChordText(b.chords[1]) + '\n';
  return out;
}

void Keymap::Load(std::string_view text) {
  ResetAll();
  // First everything that was changed lets go of its keys, so that two that swapped do not take them from each other again.
  for (const bool clear : {true, false})
    for (std::string_view rest = text; !rest.empty();) {
      std::string_view line = rest.substr(0, rest.find('\n'));
      rest.remove_prefix(std::min(rest.size(), line.size() + 1));
      if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
      const std::size_t one = line.find('\t'), two = one == line.npos ? one : line.find('\t', one + 1);
      if (two == line.npos) continue;
      KeyBinding* b = Get(line.substr(0, one));
      Chord chords[2];
      if (!b || !ParseChord(line.substr(one + 1, two - one - 1), chords[0]) || !ParseChord(line.substr(two + 1), chords[1])) continue;
      if (clear) b->chords[0] = b->chords[1] = {};
      else for (int i = 0; i < 2; ++i) if (chords[i].key) Set(b->id, i, chords[i]);
    }
  if (KeyBinding* b = Get("free-camera"); !b->chords[0].key && !b->chords[1].key) Reset(b->id);
}
}  // namespace dolly
