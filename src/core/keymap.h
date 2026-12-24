#pragma once
// The keys a person can change, with their usual values: the ones the other Directors use. A key is a Windows virtual-key code.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace dolly {
// A key, or a middle or side mouse button, and what is held with it. 0 is no key.
struct Chord {
  int key = 0;
  bool ctrl = false, shift = false, alt = false;
  bool operator==(const Chord&) const = default;
};
std::string ChordText(const Chord& chord);           // "Ctrl+Shift+S", "Middle mouse", "[", "Num +"; "" for no key
bool ParseChord(std::string_view text, Chord& out);  // the same the other way, in any case

// Everywhere: whenever Dolly is up. Flight: while the mouse turns the camera. Editor: while it moves the pointer.
enum class KeyScope : std::uint8_t { Everywhere, Flight, Editor };
struct KeyBinding {
  const char *id, *title;
  KeyScope scope = KeyScope::Editor;
  bool held = false;      // acts for as long as it is down
  bool always = false;    // works with Dolly closed too
  Chord chords[2];
};
const std::vector<KeyBinding>& DefaultBindings();

// What a text field needs for itself while something is typed into it.
bool FieldKeeps(const Chord& chord);
// Keys the game's port has a use for whatever Dolly does.
bool GameKeeps(int key);

class Keymap {
 public:
  Keymap() : bindings_(DefaultBindings()) {}
  const std::vector<KeyBinding>& bindings() const { return bindings_; }
  const KeyBinding* Find(std::string_view id) const;
  // The binding a press belongs to, or null. A held key belongs to nobody: ask Held.
  const KeyBinding* Press(const Chord& pressed, bool flying) const;
  bool Uses(const KeyBinding& b, const Chord& pressed) const;  // exactly this, not just the key without its Ctrl
  // With the pointer out, a key that means something there, or one pressed with Ctrl, does not fly.
  bool Held(std::string_view id, const bool (&down)[256], bool flying = true, bool ctrl_flies = true) const;  // ctrl_flies: Ctrl counts for flying, not for a chord

  // Takes the chord away from whatever could see the same press, and says what that was. False when it cannot be used.
  bool Set(std::string_view id, int slot, const Chord& chord, std::string* taken_from = nullptr);
  bool Clear(std::string_view id, int slot);  // false for the last key that opens Dolly
  void Reset(std::string_view id);
  void ResetAll();
  bool IsDefault(std::string_view id) const;

  std::string Save() const;  // only what was changed, one binding a line
  void Load(std::string_view text);
  unsigned revision() const { return revision_; }

 private:
  KeyBinding* Get(std::string_view id);
  const KeyBinding* Exact(const Chord& chord, KeyScope own) const;
  bool Take(const KeyBinding& from, const Chord& chord, std::string* taken_from);
  std::vector<KeyBinding> bindings_;
  unsigned revision_ = 1;
};
}  // namespace dolly
