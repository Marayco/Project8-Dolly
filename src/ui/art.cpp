#include "ui/art.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <span>

#include "core/inflate.h"

namespace dolly::art {
namespace {
using Bytes = std::vector<std::uint8_t>;
Picture g_pictures[kCount];
Font g_letters;

constexpr std::uint32_t kPictureType = 0xDAD5E950, kFontType = 0x7E1ABC70, kLast = 0x2CB3EF3B, kLastToo = 0xB524565F;
constexpr std::uint32_t kNames[kCount] = {
    0x4C33E0C4,  // white panel with scratched edges
    0xF9C30BAE,  // brush stroke that breaks up at its right end
    0x0F1B754D,  // swatch behind a chosen tab
    0x77B96927,  // scribble
    0x2C739449,  // paper strip
    0xC94D6A2A,  // rough stroke
    0x450DC6BC,  // streaked strip
    0x54A44ED5,  // P8 star
    0x3624A5EB,  // white star
    0x94341367,  // black strip with rough ends
    0x436967F9,  // soft strip
};

std::uint32_t U32(std::span<const std::uint8_t> b, std::size_t at) { return at + 4 <= b.size() ? b[at] << 24 | b[at + 1] << 16 | b[at + 2] << 8 | b[at + 3] : 0; }
std::uint16_t U16(std::span<const std::uint8_t> b, std::size_t at) { return at + 2 <= b.size() ? static_cast<std::uint16_t>(b[at] << 8 | b[at + 1]) : std::uint16_t{0}; }
float F32(std::span<const std::uint8_t> b, std::size_t at) {
  const std::uint32_t v = U32(b, at);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}

Bytes Unpack(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  const Bytes packed{std::istreambuf_iterator<char>(in), {}};
  Bytes out;
  if (packed.empty() || !Inflate(packed, out)) out.clear();
  return out;
}

// Every file of one type in an archive whose data follows its index.
template <class Use>
void Each(const Bytes& archive, std::uint32_t type, Use use) {
  const std::span<const std::uint8_t> all(archive);
  for (std::size_t at = 0; at + 32 <= all.size(); at += 32) {
    const std::uint32_t kind = U32(all, at);
    if (kind == kLast || kind == kLastToo) break;
    const std::size_t start = at + U32(all, at + 4), size = U32(all, at + 8);
    if (kind == type && start < all.size() && size <= all.size() - start) use(U32(all, at + 16), all.subspan(start, size));
  }
}

// Where a 16-byte block of a tiled Xbox 360 texture is kept.
std::size_t Tiled(std::uint32_t x, std::uint32_t y, std::uint32_t wide) {
  constexpr std::uint32_t log = 4;
  const std::uint32_t aligned = (wide + 31) & ~31u, macro = ((x >> 5) + (y >> 5) * (aligned >> 5)) << (log + 7), micro = ((x & 7) + ((y & 6) << 2)) << log;
  const std::uint32_t o = macro + ((micro & ~15u) << 1) + (micro & 15) + ((y & 8) << (3 + log)) + ((y & 1) << 4);
  return (((o & ~511u) << 3) + ((o & 448) << 2) + (o & 63) + ((y & 16) << 7) + (((((y & 8) >> 2) + (x >> 3)) & 3) << 6)) >> log;
}

struct Block {
  std::uint8_t alpha[16];
  std::uint32_t colour[16];
};
void Decode(const std::uint8_t* stored, bool colours, Block& out) {
  std::uint8_t b[16];
  for (int i = 0; i < 16; ++i) b[i] = stored[i ^ 1];
  int a[8] = {b[0], b[1]};
  for (int i = 1; i < 7; ++i) a[i + 1] = b[0] > b[1] ? ((7 - i) * b[0] + i * b[1]) / 7 : i < 5 ? ((5 - i) * b[0] + i * b[1]) / 5 : i == 5 ? 0 : 255;
  std::uint64_t bits = 0;
  for (int i = 0; i < 6; ++i) bits |= static_cast<std::uint64_t>(b[2 + i]) << (8 * i);
  for (int i = 0; i < 16; ++i) out.alpha[i] = static_cast<std::uint8_t>(a[bits >> (3 * i) & 7]);
  if (!colours) return;
  int c[4][3];
  for (int i = 0; i < 2; ++i) {
    const int v = b[8 + 2 * i] | b[9 + 2 * i] << 8;
    c[i][0] = (v >> 11 & 31) * 255 / 31;
    c[i][1] = (v >> 5 & 63) * 255 / 63;
    c[i][2] = (v & 31) * 255 / 31;
  }
  for (int k = 0; k < 3; ++k) c[2][k] = (2 * c[0][k] + c[1][k]) / 3, c[3][k] = (c[0][k] + 2 * c[1][k]) / 3;
  for (int i = 0; i < 16; ++i) {
    const int* p = c[b[12 + i / 4] >> (2 * (i % 4)) & 3];
    out.colour[i] = static_cast<std::uint32_t>(p[0] | p[1] << 8 | p[2] << 16);
  }
}

Picture ReadPicture(std::span<const std::uint8_t> file) {
  const int w = U16(file, 8), h = U16(file, 10), wide = (w + 3) / 4, high = (h + 3) / 4;
  if (w < 4 || h < 4 || w > 2048 || h > 2048 || file.size() < 0x1010 || file[0x16] != 5) return {};
  const auto data = file.subspan(0x1000);
  std::vector<std::uint32_t> all(static_cast<std::size_t>(wide) * 4 * high * 4);
  int strongest = 0;
  for (int y = 0; y < high; ++y)
    for (int x = 0; x < wide; ++x) {
      const std::size_t at = Tiled(x, y, wide) * 16;
      if (at + 16 > data.size()) return {};
      Block b;
      Decode(data.data() + at, true, b);
      for (int i = 0; i < 16; ++i) {
        strongest = std::max<int>(strongest, b.alpha[i]);
        all[static_cast<std::size_t>(y * 4 + i / 4) * wide * 4 + x * 4 + i % 4] = b.colour[i] | static_cast<std::uint32_t>(b.alpha[i]) << 24;
      }
    }
  // The console treats 128 as solid.
  const bool half = strongest <= 130;
  int x0 = w, y0 = h, x1 = 0, y1 = 0;
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      std::uint32_t& p = all[static_cast<std::size_t>(y) * wide * 4 + x];
      if (half) p = (p & 0xFFFFFF) | std::min(255u, (p >> 24) * 2) << 24;
      if (p >> 24 > 24) x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x + 1), y1 = std::max(y1, y + 1);
    }
  if (x1 <= x0 || y1 <= y0) return {};
  Picture out{x1 - x0, y1 - y0, {}};
  for (int y = y0; y < y1; ++y) out.pixels.insert(out.pixels.end(), all.begin() + y * wide * 4 + x0, all.begin() + y * wide * 4 + x1);
  return out;
}

Font ReadFont(std::span<const std::uint8_t> file) {
  constexpr std::size_t kMap = 12, kGlyphs = 0x2009C, kTexture = 0x28000;
  Font f;
  if (file.size() < kTexture + 0x1010 || U32(file, kTexture) >> 8 != 0x0A2811) return {};
  f.line = static_cast<int>(U32(file, 0));
  f.base = static_cast<int>(U32(file, 4));
  f.width = U16(file, kTexture + 8);
  f.height = U16(file, kTexture + 10);
  const int wide = f.width / 4, high = (f.height + 3) / 4;
  const auto data = file.subspan(kTexture + 0x1000);
  if (f.line < 8 || f.line > 200 || f.base < 4 || f.base > f.line || wide < 1 || f.height < 4 || data.size() < static_cast<std::size_t>(wide) * high * 16) return {};
  f.map.resize(0x10000);
  int last = 0;
  for (std::size_t i = 0; i < f.map.size(); ++i) last = std::max<int>(last, f.map[i] = U16(file, kMap + i * 2));
  if (kGlyphs + (last + 1) * 24u > kTexture) return {};
  for (int i = 0; i <= last; ++i) {
    const std::size_t at = kGlyphs + i * 24u;
    Glyph g{static_cast<int>(F32(file, at) * f.width + 0.5f), static_cast<int>(F32(file, at + 4) * f.height + 0.5f), U16(file, at + 16), U16(file, at + 18), U16(file, at + 20)};
    if (g.x < 0 || g.y < 0 || g.x + g.width > f.width || g.y + g.height > f.height) g = {};
    f.glyphs.push_back(g);
  }
  f.pixels.resize(static_cast<std::size_t>(wide) * 4 * high * 4);
  for (int y = 0; y < high; ++y)
    for (int x = 0; x < wide; ++x) {
      Block b;
      Decode(data.data() + (static_cast<std::size_t>(y) * wide + x) * 16, false, b);
      for (int i = 0; i < 16; ++i) f.pixels[static_cast<std::size_t>(y * 4 + i / 4) * f.width + x * 4 + i % 4] = static_cast<std::uint8_t>(std::min(255, b.alpha[i] * 2));
    }
  return f;
}
}  // namespace

void Load(const std::filesystem::path& game_data) {
  const auto packed = game_data / "DATA" / "COMPRESSED";
  Each(Unpack(packed / "FONTS" / "text_a1.pak.xen"), kFontType, [](std::uint32_t, std::span<const std::uint8_t> file) {
    if (!g_letters) g_letters = ReadFont(file);
  });
  Bytes pictures = Unpack(packed / "ZONES" / "global.pak.xen");
  const Bytes data = Unpack(packed / "ZONES" / "global.pab.xen");
  pictures.insert(pictures.end(), data.begin(), data.end());
  Each(pictures, kPictureType, [](std::uint32_t name, std::span<const std::uint8_t> file) {
    for (int i = 0; i < kCount; ++i)
      if (kNames[i] == name && !g_pictures[i]) g_pictures[i] = ReadPicture(file);
  });
}
const Picture& Get(Id id) { return g_pictures[id]; }
const Font& Letters() { return g_letters; }
}  // namespace dolly::art
