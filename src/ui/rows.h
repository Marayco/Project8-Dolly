#pragma once
// The rows of Dolly's lists, like the ones on the game's own selection screens.
#include <cstdio>
#include <string>

#include "imgui.h"
#include "ui/style.h"

namespace dolly::ui {
inline float g = 1;  // interface scale
inline constexpr float kMargin = 60;  // everything starts and ends this far from the sides
inline constexpr float kInset = 20;   // and words this far into a row
inline constexpr float kRowHeight = 40, kGap = 3, kText = 25;

inline std::string Format(const char* format, auto... values) {
  char text[256];
  std::snprintf(text, sizeof text, format, values...);
  return text;
}

struct Row {
  ImVec2 a, b;
  bool pressed = false, hovered = false, held = false, started = false;
  float middle = 0;
  ImDrawList* list = nullptr;
  art::Id paper = art::kRowA;
};
Row Strip(const char* id, bool lit, bool clickable = true);
float Inset(const Row& r);
void Label(const Row& r, const char* text, ImU32 colour = kInk);
bool Slider(const char* label, float& value, float low, float high, float usual, const std::string& shown);
int Choice(const char* label, const char* const* names, int count, int chosen);  // the one that was clicked, or -1
bool Switch(const char* label, bool on, const char* yes, const char* no, const char* key = nullptr);
bool Action(const char* label, ImU32 colour = kInk);
int Stepper(const char* label, const char* const* names, int count, int chosen);  // the new choice, or -1
// Many names, two in a row. The one that was clicked, or -1.
int Names(const char* id, const char* const* names, int count, int chosen);
// Room for something typed at the right of a row.
void Field(const Row& r, float from, float to);
void EndField(const Row& r, float from, float to, ImVec2 back);
void Title(const char* text);
void Section(const char* text);
void Hint(const char* text);
}  // namespace dolly::ui
