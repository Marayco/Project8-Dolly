#pragma once
// Everybody the game lets you skate as.
#include <cstdint>
#include <string_view>

namespace dolly {
struct Skater {
  const char* id;     // for commands and files of our own
  const char* name;   // as the game's menus say it
  std::uint32_t key;  // the game's own name for him, as a checksum
  int lock;           // which of the game's flags unlocks him; 0 when he is always there
};
inline constexpr Skater kSkaters[] = {{"classic", "Classic Skater", 0x4B49B79F, 0},
                                      {"career", "Career Skater", 0xD7A403AE, 0},
                                      {"hawk", "Tony Hawk", 0xD32209F9, 0},
                                      {"adams", "Lyn-z Adams Hawkins", 0x7981A230, 0},
                                      {"burnquist", "Bob Burnquist", 0x4AF584C1, 0},
                                      {"dollin", "Dustin Dollin", 0xE83215C2, 0},
                                      {"huston", "Nyjah Huston", 0xF9B5481D, 0},
                                      {"margera", "Bam Margera", 0x0719EE3F, 0},
                                      {"mullen", "Rodney Mullen", 0x49D88425, 0},
                                      {"rodriguez", "Paul Rodriguez", 0x3FC801D4, 0},
                                      {"sheckler", "Ryan Sheckler", 0x8D9BEAA7, 0},
                                      {"song", "Daewon Song", 0xCC12115E, 0},
                                      {"vallely", "Mike Vallely", 0xAD3C2F60, 0},
                                      {"williams", "Stevie Williams", 0x17F6C8B6, 0},
                                      {"barker", "Travis Barker", 0x8C666DD4, 700},
                                      {"hosoi", "Christian Hosoi", 0x7366ABA6, 701},
                                      {"staab", "Kevin Staab", 0xF5BD5EB3, 703},
                                      {"dick", "Officer Dick", 0xF41EE5CE, 716},
                                      {"lee", "Jason Lee", 0x64211E9C, 702},
                                      {"ripper", "Grim Ripper", 0x9F590BAE, 718},
                                      {"photographer", "Photographer", 0x22C31B36, 705},
                                      {"guard", "Security Guard", 0xF01009CE, 707},
                                      {"nerd", "Nerd", 0x5EA92FB7, 708},
                                      {"bum", "Bum", 0xB9065FDC, 709},
                                      {"beaver", "Beaver Mascot", 0x7BBF3C4C, 710},
                                      {"pat", "Pat", 0xB49FB975, 712},
                                      {"filmer", "Filmer", 0x3060A032, 706},
                                      {"local", "Local Skater", 0x488EA726, 713},
                                      {"dad", "Dad", 0xEAF94C9F, 704},
                                      {"colonel", "Colonel", 0xAB5D7315, 715},
                                      {"neversoft", "Neversoft Mascot", 0xEC3B4475, 711},
                                      {"voodoo", "Voodoo Doll", 0x9BD7DF14, 717}};
inline constexpr int kSkaterCount = static_cast<int>(sizeof kSkaters / sizeof *kSkaters);
constexpr int SkaterById(std::string_view id) {
  for (int i = 0; i < kSkaterCount; ++i)
    if (id == kSkaters[i].id) return i;
  return -1;
}
constexpr int SkaterByKey(std::uint32_t key) {
  for (int i = 0; i < kSkaterCount; ++i)
    if (key == kSkaters[i].key) return i;
  return -1;
}
}  // namespace dolly
