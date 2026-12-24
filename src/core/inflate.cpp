#include "core/inflate.h"

namespace dolly {
namespace {
struct Bits {
  const std::vector<std::uint8_t>& in;
  std::size_t at = 0;
  std::uint32_t held = 0;
  int count = 0;
  bool bad = false;
  std::uint32_t Take(int n) {
    while (count < n) {
      if (at >= in.size()) return bad = true, 0;
      held |= static_cast<std::uint32_t>(in[at++]) << count;
      count += 8;
    }
    const std::uint32_t v = held & ((1u << n) - 1);
    held >>= n;
    count -= n;
    return v;
  }
};

// Building and reading the codes follows puff.c 2.3, copyright (C) 2002-2013 Mark Adler, zlib licence: rewritten and shortened here,
// so this is not the original. See THIRD_PARTY_NOTICES.md.
struct Codes {
  std::uint16_t count[16] = {}, symbol[288] = {};
  // False when more codes are claimed than fit.
  bool Build(const std::uint8_t* lengths, int n) {
    for (auto& c : count) c = 0;
    for (int i = 0; i < n; ++i) ++count[lengths[i]];
    count[0] = 0;
    int left = 1;
    for (int i = 1; i < 16; ++i)
      if ((left = left * 2 - count[i]) < 0) return false;
    std::uint16_t next[16] = {};
    for (int i = 1; i < 15; ++i) next[i + 1] = next[i] + count[i];
    for (int i = 0; i < n; ++i)
      if (lengths[i]) symbol[next[lengths[i]]++] = static_cast<std::uint16_t>(i);
    return true;
  }
  int Read(Bits& b) const {
    int code = 0, first = 0, index = 0;
    for (int i = 1; i < 16 && !b.bad; ++i) {
      code |= static_cast<int>(b.Take(1));
      if (code - count[i] < first) return symbol[index + code - first];
      index += count[i];
      first = (first + count[i]) * 2;
      code *= 2;
    }
    b.bad = true;
    return 0;
  }
};

constexpr std::uint16_t kLength[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr std::uint8_t kLengthBits[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr std::uint16_t kFar[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr std::uint8_t kFarBits[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
constexpr std::uint8_t kOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
}  // namespace

bool Inflate(const std::vector<std::uint8_t>& in, std::vector<std::uint8_t>& out, std::size_t most) {
  Bits b{in};
  out.clear();
  for (bool last = false; !last && !b.bad;) {
    last = b.Take(1) != 0;
    const std::uint32_t kind = b.Take(2);
    if (kind == 3) return false;
    if (kind == 0) {
      b.held = 0;
      b.count = 0;
      if (b.at + 4 > in.size()) return false;
      const std::size_t n = in[b.at] | in[b.at + 1] << 8;
      b.at += 4;
      if (b.at + n > in.size() || out.size() + n > most) return false;
      out.insert(out.end(), in.begin() + static_cast<std::ptrdiff_t>(b.at), in.begin() + static_cast<std::ptrdiff_t>(b.at + n));
      b.at += n;
      continue;
    }
    std::uint8_t lengths[320] = {};
    int literals = 288, fars = 30;
    if (kind == 1) {
      for (int i = 0; i < 288; ++i) lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
      for (int i = 0; i < 30; ++i) lengths[288 + i] = 5;
    } else {
      literals = static_cast<int>(b.Take(5)) + 257;
      fars = static_cast<int>(b.Take(5)) + 1;
      const int n = static_cast<int>(b.Take(4)) + 4;
      if (literals > 286 || fars > 30) return false;
      std::uint8_t little[19] = {};
      for (int i = 0; i < n; ++i) little[kOrder[i]] = static_cast<std::uint8_t>(b.Take(3));
      Codes codes;
      if (!codes.Build(little, 19)) return false;
      for (int i = 0; i < literals + fars && !b.bad;) {
        const int s = codes.Read(b);
        if (s < 16) {
          lengths[i++] = static_cast<std::uint8_t>(s);
          continue;
        }
        if (s == 16 && !i) return false;
        const std::uint8_t again = s == 16 ? lengths[i - 1] : std::uint8_t{0};
        int times = static_cast<int>(s == 16 ? 3 + b.Take(2) : s == 17 ? 3 + b.Take(3) : 11 + b.Take(7));
        if (i + times > literals + fars) return false;
        while (times--) lengths[i++] = again;
      }
    }
    Codes literal, far;
    if (b.bad || !literal.Build(lengths, literals) || !far.Build(lengths + literals, fars)) return false;
    while (!b.bad) {
      const int s = literal.Read(b);
      if (s == 256) break;
      if (s < 256) {
        out.push_back(static_cast<std::uint8_t>(s));
      } else {
        if (s > 285) return false;
        const std::size_t n = kLength[s - 257] + b.Take(kLengthBits[s - 257]);
        const int f = far.Read(b);
        if (f > 29) return false;
        const std::size_t back = kFar[f] + b.Take(kFarBits[f]);
        if (b.bad || back > out.size() || out.size() + n > most) return false;
        for (std::size_t i = 0; i < n; ++i) out.push_back(out[out.size() - back]);
      }
      if (out.size() > most) return false;
    }
  }
  return !b.bad;
}
}  // namespace dolly
