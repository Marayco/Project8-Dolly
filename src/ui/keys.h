#pragma once
// The keys as the menu shows them and lets them be changed.
#include <filesystem>
#include <string>
#include <string_view>

#include "core/keymap.h"
#include "ui/menu.h"

namespace dolly::ui {
Keymap& Map();
void LoadKeys(const std::filesystem::path& file);  // and saves every change there

// A binding's key the way Keys draws it, "" when it has none; and as a word in a sentence.
std::string Caps(std::string_view id);
std::string Caps(const Chord& chord);
std::string Word(std::string_view id);

bool Listening();  // the next press is the new key for a binding
void Hear(const Chord& pressed);
void StopListening();
void KeysList();

// The search over everything Dolly can do.
void OpenPalette();
void ClosePalette();
bool PaletteOpen();
void Palette(const Stage& stage);
}  // namespace dolly::ui
