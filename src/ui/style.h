#pragma once
// The look of Project 8's own menus: its lettering, its paint and its colours.
#include <string_view>

#include "imgui.h"
#include "ui/art.h"

namespace dolly::ui {
inline constexpr ImU32 kRed = IM_COL32(134, 37, 42, 255),        // the band of the main menu
    kDeepRed = IM_COL32(112, 22, 36, 255),                       // a chosen row
    kMaroon = IM_COL32(74, 30, 42, 255),                         // behind a list's title
    kNight = IM_COL32(50, 66, 108, 232),                         // the strip the tabs sit on
    kSkyBlue = IM_COL32(140, 186, 240, 255),                     // words on that strip
    kPaper = IM_COL32(236, 235, 232, 255), kInk = IM_COL32(0, 34, 46, 255), kRust = IM_COL32(84, 22, 8, 255),
    kLight = IM_COL32(222, 222, 220, 255), kGrey = IM_COL32(188, 188, 188, 255);

void LoadFonts();  // art::Load comes first
void ApplyStyle(float scale);

enum class Align { Left, Middle, Right };
// Everything below fades with the current style's alpha, so disabled things look disabled.
void Paint(ImDrawList* list, art::Id id, ImVec2 a, ImVec2 b, ImU32 tint);
// Keeps the rough ends of a picture their own size when it is drawn longer or shorter.
void PaintLong(ImDrawList* list, art::Id id, ImVec2 a, ImVec2 b, ImU32 tint, float left = 0.12f, float right = 0.12f);
float Width(float size, std::string_view text, float spacing = 0);
// y is the middle of the capitals. Returns how wide the words came out.
float Write(ImDrawList* list, float x, float y, float size, ImU32 colour, std::string_view text, Align align = Align::Left, float spacing = 0);
// Keys as they look on a keyboard: "W A S D", or "E/Q". An underscore is a space inside a key, < and > are the arrow keys.
float Keys(ImDrawList* list, float x, float y, float size, std::string_view keys, bool measure = false);
}  // namespace dolly::ui
