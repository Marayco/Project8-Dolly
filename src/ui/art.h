#pragma once
// The game's own lettering and menu paint, read from the player's game folder each time Dolly starts. None of it is part of Dolly.
#include <cstdint>
#include <filesystem>
#include <vector>

namespace dolly::art {
struct Picture {
  int width = 0, height = 0;
  std::vector<std::uint32_t> pixels;  // RGBA, empty borders cut off
  explicit operator bool() const { return !pixels.empty(); }
};
enum Id {
  kPanel, kHeader, kSwatch, kScribble, kRow, kStroke, kLane, kLogo, kStar, kBlack, kSky,
  // Made from the paper strip, with the ends and edges a dry brush leaves.
  kRowA, kRowB, kRowC, kTick, kCount
};
struct Glyph {
  int x = 0, y = 0, width = 0, height = 0, ascent = 0;
};
struct Font {
  int line = 0, base = 0;
  int width = 0, height = 0;
  std::vector<std::uint8_t> pixels;  // coverage
  std::vector<std::uint16_t> map;    // UTF-16 unit to glyph
  std::vector<Glyph> glyphs;
  int Find(unsigned c) const { return c < map.size() && (map[c] || c == 'A') ? map[c] : -1; }
  explicit operator bool() const { return !pixels.empty(); }
};

// Safe to call without the files: whatever could not be read stays empty, and the menu draws plain shapes and letters.
void Load(const std::filesystem::path& game_data);
const Picture& Get(Id id);
const Font& Letters();
}  // namespace dolly::art
