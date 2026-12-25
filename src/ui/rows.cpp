#include "ui/rows.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace dolly::ui {
constexpr float kEnds = 0.12f;  // the rough part of a row at each end
Row Strip(const char* id, bool lit, bool clickable) {
  Row r;
  r.list = ImGui::GetWindowDrawList();
  r.a = ImGui::GetCursorScreenPos();
  r.b = {r.a.x + ImGui::GetContentRegionAvail().x, r.a.y + std::round(kRowHeight * g)};
  r.middle = (r.a.y + r.b.y) / 2;
  if (clickable) {
    ImGui::SetNextItemAllowOverlap();
    r.pressed = ImGui::InvisibleButton(id, {r.b.x - r.a.x, r.b.y - r.a.y});
    r.hovered = ImGui::IsItemHovered();
    r.held = ImGui::IsItemActive();
    r.started = ImGui::IsItemActivated();
  } else {
    ImGui::Dummy({r.b.x - r.a.x, r.b.y - r.a.y});
  }
  ImGui::Dummy({0, std::round(kGap * g)});
  // Three of them take turns, so that no two rows on top of each other have the same edge.
  r.paper = static_cast<art::Id>(art::kRowA + static_cast<int>((r.a.y - ImGui::GetWindowPos().y) / ((kRowHeight + kGap) * g) + 0.5f) % 3);
  PaintLong(r.list, r.paper, r.a, r.b, lit ? kDeepRed : r.hovered ? IM_COL32_WHITE : IM_COL32(226, 226, 226, 240), kEnds, kEnds);
  if (r.hovered && !lit) Paint(r.list, art::kTick, {r.a.x + 2 * g, r.a.y - g}, {r.a.x + 12 * g, r.b.y + g}, kRed);
  return r;
}
float Inset(const Row& r) { return r.a.x + (kInset + (r.hovered ? 4 : 0)) * g; }
void Label(const Row& r, const char* text, ImU32 colour) { Write(r.list, Inset(r), r.middle, kText * g, colour, text); }

// The number fills the row from the left, the way paint would. Double-click puts back the usual value.
bool Slider(const char* label, float& value, float low, float high, float usual, const std::string& shown) {
  const Row r = Strip(label, false);
  bool changed = false;
  const auto place = [&](float v) { return std::round(r.a.x + std::clamp((v - low) / (high - low), 0.f, 1.f) * (r.b.x - r.a.x)); };
  if (r.held && ImGui::GetIO().MouseClickedLastCount[0] < 2 && (r.started || ImGui::GetIO().MouseDelta.x != 0)) {
    const float share = std::clamp((ImGui::GetIO().MousePos.x - r.a.x) / (r.b.x - r.a.x), 0.f, 1.f);
    value = low + share * (high - low);
    changed = true;
  }
  if (r.hovered && ImGui::IsMouseDoubleClicked(0)) value = usual, changed = true;
  // What can go both ways is filled from its middle.
  const float cut = place(value), zero = low < 0 && high > 0 ? place(0) : r.a.x, from = std::min(cut, zero), to = std::max(cut, zero);
  const auto words = [&](ImU32 colour) {
    Label(r, label, colour);
    Write(r.list, r.b.x - kInset * g, r.middle, kText * g, colour, shown, Align::Right);
  };
  words(kInk);
  const float mark = place(usual);
  if (usual > low && usual < high) Paint(r.list, art::kTick, {mark - 2.5f * g, r.b.y - 12 * g}, {mark + 2.5f * g, r.b.y - g}, IM_COL32(0, 34, 46, 150));
  if (to > from) {
    // A stroke of its own, so where it stops is as rough as where the row does.
    const float out = 5 * g, a = from > r.a.x + 1 ? from - out : r.a.x, b = to < r.b.x - 1 ? to + out : r.b.x;
    PaintLong(r.list, r.paper, {a, r.a.y}, {b, r.b.y}, r.hovered ? IM_COL32(74, 104, 168, 255) : IM_COL32(60, 86, 142, 255), kEnds, kEnds);
    // Letters change colour where the paint is still thick enough to read them on.
    const float thick = to < r.b.x - 1 ? to - 15 * g : to;
    r.list->PushClipRect({from, r.a.y}, {thick, r.b.y}, true);
    words(kLight);
    r.list->PopClipRect();
    r.list->PushClipRect({std::max(thick, from), r.a.y}, {b, r.b.y}, true);
    words(kInk);
    r.list->PopClipRect();
  }
  const float at = std::clamp(cut, r.a.x + 8 * g, r.b.x - 8 * g);
  // On a word only its ends show, above and below the letters.
  const bool on_words = at < Inset(r) + Width(kText * g, label) + 6 * g || at > r.b.x - kInset * g - Width(kText * g, shown) - 6 * g;
  const float gap = on_words ? 11 * g : 0;
  for (const auto [top, bottom] : {std::pair{r.a.y - 4 * g, r.middle - gap}, std::pair{r.middle + gap, r.b.y + 4 * g}}) {
    r.list->PushClipRect({at - 8 * g, top}, {at + 8 * g, bottom}, true);
    Paint(r.list, art::kTick, {at - 5 * g, r.a.y - 2 * g}, {at + 5 * g, r.b.y + 2 * g}, kInk);
    r.list->PopClipRect();
  }
  return changed;
}

// One of a few, side by side. Returns the one that was clicked, or -1.
int Choice(const char* label, const char* const* names, int count, int chosen) {
  const Row r = Strip(label, false, false);
  Label(r, label);
  int picked = -1;
  const float pad = 17 * g, size = kText * g;
  float x = r.b.x - (kInset - pad / g) * g;
  for (int i = count - 1; i >= 0; --i) {
    const float w = Width(size, names[i]) + 2 * pad;
    x -= w;
    ImGui::PushID(i);
    const ImVec2 keep = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos({x, r.a.y});
    if (ImGui::InvisibleButton(label, {w, r.b.y - r.a.y})) picked = i;
    const bool over = ImGui::IsItemHovered();
    ImGui::SetCursorScreenPos(keep);
    ImGui::PopID();
    if (i == chosen) PaintLong(r.list, art::kSwatch, {x, r.a.y + 2 * g}, {x + w, r.b.y - 2 * g}, kRed);
    Write(r.list, x + w / 2, r.middle, size, i == chosen ? kLight : over ? kRed : kInk, names[i], Align::Middle);
  }
  ImGui::Dummy({});
  return picked;
}

bool Switch(const char* label, bool on, const char* yes, const char* no, const char* key) {
  const Row r = Strip(label, on);
  Label(r, label, on ? kLight : kInk);
  if (key) Keys(r.list, Inset(r) + Width(kText * g, label) + 12 * g, r.middle, 17 * g, key);
  Write(r.list, r.b.x - kInset * g, r.middle, kText * g, on ? kLight : kInk, on ? yes : no, Align::Right);
  return r.pressed;
}

bool Action(const char* label, ImU32 colour) {
  const Row r = Strip(label, false);
  Label(r, label, colour);
  const float x = r.b.x - kInset * g, t = 6 * g;
  r.list->AddTriangleFilled({x, r.middle}, {x - t * 1.3f, r.middle + t}, {x - t * 1.3f, r.middle - t}, ImGui::GetColorU32(r.hovered ? kRed : colour));
  return r.pressed;
}

// Steps through more choices than fit side by side.
int Stepper(const char* label, const char* const* names, int count, int chosen) {
  const Row r = Strip(label, false);
  Label(r, label);
  const float right = r.b.x - kInset * g, left = r.b.x - 236 * g, t = 6 * g, mouse = ImGui::GetIO().MousePos.x;
  const bool back = r.hovered && mouse < (left + right) / 2, on = r.hovered && !back;
  r.list->AddTriangleFilled({left, r.middle}, {left + t * 1.3f, r.middle - t}, {left + t * 1.3f, r.middle + t}, ImGui::GetColorU32(back ? kRed : kInk));
  r.list->AddTriangleFilled({right, r.middle}, {right - t * 1.3f, r.middle + t}, {right - t * 1.3f, r.middle - t}, ImGui::GetColorU32(on ? kRed : kInk));
  Write(r.list, (left + right) / 2, r.middle, kText * g, kInk, names[chosen], Align::Middle);
  return r.pressed ? (chosen + (back ? count - 1 : 1)) % count : -1;
}

int Names(const char* id, const char* const* names, int count, int chosen) {
  int picked = -1;
  ImGui::PushID(id);
  for (int i = 0; i < count; i += 2) {
    const Row r = Strip("names", false, false);
    const float middle = (r.a.x + r.b.x) / 2;
    for (int k = i; k < std::min(i + 2, count); ++k) {
      const float a = k == i ? r.a.x : middle, b = k == i ? middle : r.b.x, room = b - a - (kInset + 8) * g;
      const ImVec2 keep = ImGui::GetCursorScreenPos();
      ImGui::SetCursorScreenPos({a, r.a.y});
      if (ImGui::InvisibleButton(names[k], {b - a, r.b.y - r.a.y})) picked = k;
      const bool over = ImGui::IsItemHovered(), lit = k == chosen;
      ImGui::SetCursorScreenPos(keep);
      ImGui::Dummy({});
      const float size = kText * g * std::min(1.f, room / std::max(Width(kText * g, names[k]), 1.f));
      if (lit) PaintLong(r.list, art::kSwatch, {a + 4 * g, r.a.y + 2 * g}, {b - 4 * g, r.b.y - 2 * g}, kRed);
      Write(r.list, a + kInset * g, r.middle, size, lit ? kLight : over ? kRed : kInk, names[k]);
    }
  }
  ImGui::PopID();
  return picked;
}

void Field(const Row& r, float from, float to) {
  const float size = kText * g;
  ImGui::PushFont(nullptr, kText);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {0, std::floor((r.b.y - r.a.y - size) / 2 + 1.5f * g)});
  ImGui::SetCursorScreenPos({from, r.a.y});
  ImGui::SetNextItemWidth(to - from);
}
void EndField(const Row& r, float from, float to, ImVec2 back) {
  const bool active = ImGui::IsItemActive(), over = ImGui::IsItemHovered();
  PaintLong(r.list, art::kStroke, {from - 4 * g, r.b.y - 9 * g}, {to + 4 * g, r.b.y - (active ? 3 : 4) * g}, active || over ? kRed : IM_COL32(0, 34, 46, 120), 0.06f, 0.06f);
  ImGui::PopStyleVar();
  ImGui::PopFont();
  ImGui::SetCursorScreenPos(back);
  ImGui::Dummy({});
}

void Title(const char* text) {
  ImDrawList* list = ImGui::GetWindowDrawList();
  const ImVec2 a = ImGui::GetCursorScreenPos();
  const float h = std::round(50 * g), w = ImGui::GetContentRegionAvail().x;
  PaintLong(list, art::kHeader, {a.x - 14 * g, a.y}, {a.x + w + 100 * g, a.y + h}, kMaroon, 0.1f, 0.6f);
  Write(list, a.x + kInset * g, a.y + h / 2, 38 * g, kLight, text);
  ImGui::Dummy({w, h + std::round(6 * g)});
}
void Section(const char* text) {
  const ImVec2 a = ImGui::GetCursorScreenPos();
  const float h = std::round(38 * g);
  Write(ImGui::GetWindowDrawList(), a.x + kInset * g, a.y + h * 0.56f, 28 * g, kRust, text);
  ImGui::Dummy({1, h});
}
void Hint(const char* text) {
  const float size = 23 * g, wide = ImGui::GetContentRegionAvail().x - 2 * kInset * g;
  const ImVec2 a = ImGui::GetCursorScreenPos();
  ImGui::GetWindowDrawList()->AddText(nullptr, size, {a.x + kInset * g, a.y + 6 * g}, ImGui::GetColorU32(kInk), text, nullptr, wide);
  ImGui::Dummy({1, ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, wide, text).y + 14 * g});
}
}  // namespace dolly::ui
