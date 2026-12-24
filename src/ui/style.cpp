#include "ui/style.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <string>

#include "imgui_internal.h"

namespace dolly::ui {
namespace {
// ---- the game's letters as an ImGui font. They come as one picture, so each size is a scaled copy of it.
constexpr int kSpace = 0xFFFF;
constexpr float kLower = 2.5f;  // the game keeps no room above its capitals; this centres them in the line
constexpr int kFiner = 2;       // letters sit between pixels sideways

float Scale(const ImFontBaked* baked) { return baked->Size / static_cast<float>(art::Letters().line); }

int FindGlyph(ImFontAtlas*, ImFontConfig*, ImWchar c) {
  if (c == ' ' || c == 0xA0) return kSpace;
  if (c == 0xB0) c = 0xBA;  // it has no degree sign, but one that looks the same
  return art::Letters().Find(c) + 1;
}
bool HasGlyph(ImFontAtlas*, ImFontConfig*, int glyph) { return glyph != 0; }
bool StartSize(ImFontAtlas*, ImFontConfig*, ImFontBaked* baked, void*) {
  baked->Ascent = std::ceil((art::Letters().base + kLower) * Scale(baked));
  baked->Descent = baked->Ascent - baked->Size;
  return true;
}

// How much of source pixel i a scaled pixel at [from, to) covers. Narrower than a source pixel, it blends its neighbours.
template <class Use>
void Cover(float from, float to, int count, Use use) {
  if (const float short_by = 1 - (to - from); short_by > 0) from -= short_by / 2, to += short_by / 2;
  for (int i = std::max(0, static_cast<int>(std::floor(from))); i < count && i < to; ++i) use(i, (std::min(to, i + 1.f) - std::max(from, static_cast<float>(i))) / (to - from));
}

bool LoadGlyph(ImFontAtlas* atlas, ImFontConfig* src, ImFontBaked* baked, void*, int index, ImFontGlyph* out, float* only_advance) {
  const art::Font& f = art::Letters();
  const float s = Scale(baked);
  const art::Glyph g = index == kSpace ? art::Glyph{0, 0, 9, 0, 0} : f.glyphs[index - 1];
  const float advance = (g.width + 1) * s;
  if (only_advance) return *only_advance = advance, true;
  out->AdvanceX = advance;
  if (!g.height || !g.width) return true;
  const float top = (f.base + kLower - g.ascent) * s, density = src->RasterizerDensity * baked->RasterizerDensity;
  const float dx = s * density * kFiner, dy = s * density;
  const float y0 = std::floor(top * density);
  const int w = static_cast<int>(std::ceil(g.width * dx)) + 1, h = static_cast<int>(std::ceil((top + g.height * s) * density) - y0) + 1;
  const ImFontAtlasRectId id = ImFontAtlasPackAddRect(atlas, w, h);
  if (id == ImFontAtlasRectId_Invalid) return false;
  ImVector<unsigned char>& pixels = atlas->Builder->TempBuffer;
  pixels.resize(w * h);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      float sum = 0;
      Cover((y0 + y - top * density) / dy, (y0 + y + 1 - top * density) / dy, g.height, [&](int sy, float wy) {
        Cover(x / dx, (x + 1) / dx, g.width, [&](int sx, float wx) { sum += wy * wx * f.pixels[static_cast<std::size_t>(g.y + sy) * f.width + g.x + sx]; });
      });
      pixels[y * w + x] = static_cast<unsigned char>(std::min(255.f, sum + 0.5f));
    }
  out->X0 = 0;
  out->Y0 = y0 / density;
  out->X1 = w / (density * kFiner);
  out->Y1 = (y0 + h) / density;
  out->Visible = true;
  out->PackId = id;
  ImFontAtlasBakedSetFontGlyphBitmap(atlas, baked, src, out, ImFontAtlasPackGetRect(atlas, id), pixels.Data, ImTextureFormat_Alpha8, w);
  return true;
}

// ---- the game's paint, kept beside the letters in ImGui's texture
bool Place(art::Id id, ImFontAtlasRect& rect) {
  static ImFontAtlas* owner = nullptr;
  static int places[art::kCount];
  ImFontAtlas* atlas = ImGui::GetIO().Fonts;
  if (owner != atlas) {
    owner = atlas;
    for (int& p : places) p = -1;
  }
  const art::Picture& picture = art::Get(id);
  if (!picture) return false;
  if (places[id] < 0) {
    if ((places[id] = atlas->AddCustomRect(picture.width, picture.height, &rect)) < 0) return false;
    atlas->TexPixelsUseColors = true;
    ImTextureData* texture = atlas->TexData;
    if (texture->BytesPerPixel == 4)
      for (int y = 0; y < picture.height; ++y) std::copy_n(&picture.pixels[static_cast<std::size_t>(y) * picture.width], picture.width, static_cast<std::uint32_t*>(texture->GetPixelsAt(rect.x, rect.y + y)));
  }
  return atlas->GetCustomRect(places[id], &rect);
}

// A part of a picture, given as shares of its size.
void Part(ImDrawList* list, const ImFontAtlasRect& r, ImVec2 a, ImVec2 b, float u0, float u1, ImU32 tint) {
  if (b.x <= a.x || b.y <= a.y) return;
  const float half_x = 0.5f * (r.uv1.x - r.uv0.x) / r.w, half_y = 0.5f * (r.uv1.y - r.uv0.y) / r.h, width = r.uv1.x - r.uv0.x;
  list->AddImage(ImGui::GetIO().Fonts->TexRef, a, b, {std::max(r.uv0.x + u0 * width, r.uv0.x + half_x), r.uv0.y + half_y}, {std::min(r.uv0.x + u1 * width, r.uv1.x - half_x), r.uv1.y - half_y}, tint);
}
}  // namespace

void LoadFonts() {
  ImGuiIO& io = ImGui::GetIO();
  static ImFontLoader loader;
  loader.Name = "Project 8";
  loader.FontSrcGetGlyphIndexFromCodepoint = FindGlyph;
  loader.FontSrcContainsGlyph = HasGlyph;
  loader.FontBakedInit = StartSize;
  loader.FontBakedLoadGlyph = LoadGlyph;
  const bool own = static_cast<bool>(art::Letters());
  if (own) {
    ImFontConfig config;
    config.FontLoader = &loader;
    config.SizePixels = 22;
    std::snprintf(config.Name, sizeof config.Name, "Project 8");
    io.Fonts->AddFont(&config);
  }
  // For the few signs the game has no letter for, and for everything when its files could not be read.
  char windows[MAX_PATH] = "";
  GetWindowsDirectoryA(windows, MAX_PATH);
  ImFontConfig other;
  other.MergeMode = own;
  for (const char* name : {"bahnschrift.ttf", "segoeui.ttf"}) {
    const std::string file = std::string(windows) + "\\Fonts\\" + name;
    if (GetFileAttributesA(file.c_str()) != INVALID_FILE_ATTRIBUTES && io.Fonts->AddFontFromFileTTF(file.c_str(), 22.f, &other)) return;
  }
  if (!own) io.Fonts->AddFontDefault();
}

void ApplyStyle(float scale) {
  ImGuiStyle s;
  s.FontSizeBase = 22;
  s.WindowPadding = {0, 0};
  s.WindowBorderSize = 0;
  s.WindowMinSize = {1, 1};
  s.FramePadding = {0, 0};
  s.FrameBorderSize = 0;
  s.ItemSpacing = {0, 0};
  s.DisabledAlpha = 0.42f;
  const auto set = [&](ImGuiCol i, ImU32 c) { s.Colors[i] = ImGui::ColorConvertU32ToFloat4(c); };
  for (const ImGuiCol i : {ImGuiCol_WindowBg, ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive, ImGuiCol_NavCursor}) set(i, 0);
  set(ImGuiCol_Text, kInk);
  set(ImGuiCol_InputTextCursor, kInk);
  set(ImGuiCol_TextSelectedBg, IM_COL32(134, 37, 42, 110));
  s.ScaleAllSizes(scale);
  s.FontScaleMain = scale;
  ImGui::GetStyle() = s;
}

void Paint(ImDrawList* list, art::Id id, ImVec2 a, ImVec2 b, ImU32 tint) {
  tint = ImGui::GetColorU32(tint);
  if (ImFontAtlasRect r; Place(id, r)) Part(list, r, a, b, 0, 1, tint);
  else if (id == art::kBlack) list->AddRectFilled(a, b, tint & IM_COL32_A_MASK);
  else if (id != art::kScribble && id != art::kLogo) list->AddRectFilled(a, b, tint);
}

void PaintLong(ImDrawList* list, art::Id id, ImVec2 a, ImVec2 b, ImU32 tint, float left, float right) {
  ImFontAtlasRect r;
  if (!Place(id, r)) return Paint(list, id, a, b, tint);
  tint = ImGui::GetColorU32(tint);
  const float whole = r.w * (b.y - a.y) / r.h, fit = std::min(1.f, (b.x - a.x) / std::max(whole * (left + right), 1.f));
  const float x1 = a.x + whole * left * fit, x2 = b.x - whole * right * fit;
  Part(list, r, a, {x1, b.y}, 0, left, tint);
  Part(list, r, {x1, a.y}, {x2, b.y}, left, 1 - right, tint);
  Part(list, r, {x2, a.y}, b, 1 - right, 1, tint);
}

// Bytes of the first letter.
static std::size_t Letter(std::string_view text) {
  std::size_t n = 1;
  while (n < text.size() && (text[n] & 0xC0) == 0x80) ++n;
  return n;
}

float Width(float size, std::string_view text, float spacing) {
  const float w = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, text.data(), text.data() + text.size()).x;
  const auto letters = std::count_if(text.begin(), text.end(), [](char c) { return (c & 0xC0) != 0x80; });
  return spacing && letters ? w + spacing * (letters - 1) : w;
}

float Write(ImDrawList* list, float x, float y, float size, ImU32 colour, std::string_view text, Align align, float spacing) {
  const float w = Width(size, text, spacing);
  if (align == Align::Middle) x -= w / 2;
  if (align == Align::Right) x -= w;
  const float middle = art::Letters() ? 0.455f : 0.5f;  // of the capitals, down the line
  ImVec2 at{std::round(x), std::round(y - middle * size)};
  colour = ImGui::GetColorU32(colour);
  if (!spacing) return list->AddText(nullptr, size, at, colour, text.data(), text.data() + text.size()), w;
  while (!text.empty()) {
    const std::string_view one = text.substr(0, Letter(text));
    list->AddText(nullptr, size, at, colour, one.data(), one.data() + one.size());
    at.x += Width(size, one) + spacing;
    text.remove_prefix(one.size());
  }
  return w;
}

float Keys(ImDrawList* list, float x, float y, float size, std::string_view keys, bool measure) {
  const float start = x, height = std::round(size * 1.16f), little = size * 0.8f, gap = std::round(size * 0.14f);
  while (!keys.empty()) {
    const std::size_t end = std::min(keys.find_first_of(" /"), keys.size());
    std::string key(keys.substr(0, end));
    std::replace(key.begin(), key.end(), '_', ' ');
    std::replace(key.begin(), key.end(), '\x02', '/');
    const bool arrow = key == "<" || key == ">";
    const float width = arrow ? height : std::max(height, std::round(Width(little, key) + size * 0.56f));
    if (!measure) {
      const ImVec2 a{std::round(x), std::round(y - height / 2)}, b{std::round(x) + width, a.y + height};
      const float round = size * 0.2f;
      list->AddRectFilled({a.x, a.y + 1}, {b.x, b.y + std::round(size * 0.1f)}, ImGui::GetColorU32(IM_COL32(18, 18, 20, 255)), round);
      list->AddRectFilled(a, b, ImGui::GetColorU32(IM_COL32(150, 151, 153, 255)), round);
      list->AddRectFilledMultiColor({a.x + round, a.y + 1}, {b.x - round, b.y - 1}, ImGui::GetColorU32(IM_COL32(222, 222, 220, 255)), ImGui::GetColorU32(IM_COL32(222, 222, 220, 255)),
                                    ImGui::GetColorU32(IM_COL32(150, 151, 153, 255)), ImGui::GetColorU32(IM_COL32(150, 151, 153, 255)));
      constexpr ImU32 dark = IM_COL32(24, 24, 28, 255);
      if (arrow) {
        const float t = size * 0.24f, d = key == "<" ? -t : t, x_ = (a.x + b.x) / 2, y_ = (a.y + b.y) / 2;
        const ImVec2 tip{x_ + d, y_}, up{x_ - d * 0.8f, y_ - t}, down{x_ - d * 0.8f, y_ + t};
        list->AddTriangleFilled(tip, d > 0 ? down : up, d > 0 ? up : down, ImGui::GetColorU32(dark));
      } else {
        Write(list, (a.x + b.x) / 2, y, little, dark, key, Align::Middle);
      }
    }
    x += width;
    if (end >= keys.size()) break;
    if (keys[end] == '/') {
      if (!measure) Write(list, x + size * 0.28f, y, size, kGrey, "/", Align::Middle);
      x += size * 0.56f;
    } else {
      x += gap;
    }
    keys.remove_prefix(end + 1);
  }
  return x - start;
}
}  // namespace dolly::ui
