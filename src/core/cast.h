#pragma once
// Everyone and everything else in a take: people, cars, the board that comes loose in a fall. They come and go, so each has a
// track of its own.
#include <cstdint>
#include <string>
#include <vector>

#include "core/body.h"

namespace dolly {
enum class Role : std::uint32_t { Person, Car, LooseBoard };
struct Actor {
  std::uint32_t name = 0;      // the game's own name for it
  std::uint32_t kind = 0;      // what sort of object it is
  std::uint32_t look = 0;      // a fingerprint of the model
  std::uint32_t skeleton = 0;  // a fingerprint of the bone names
  std::uint32_t bones = 0;
  Role role = Role::Person;
  bool operator==(const Actor&) const = default;
};

class Cast {
 public:
  void Clear() { tracks_.clear(); }
  bool empty() const { return tracks_.empty(); }
  std::size_t size() const { return tracks_.size(); }
  const Actor& actor(std::size_t i) const { return tracks_[i].actor; }
  std::size_t bytes() const;
  double first(std::size_t i) const { return tracks_[i].samples.empty() ? 0 : tracks_[i].samples.front().time; }

  std::size_t Enter(const Actor& actor);
  // Where it is, and its bones: bones + 1 parts. Times go forward; standing still costs next to nothing.
  void Add(std::size_t i, double time, const Matrix* parts);
  void Away(std::size_t i, double time);  // out of sight from here on
  bool At(std::size_t i, double time, std::vector<Matrix>& out) const;  // false while it is out of sight

  void Save(std::string& out) const;
  bool Load(const char* data, std::size_t size);  // leaves the cast alone when it fails

 private:
  static constexpr std::uint32_t kAway = 0xFFFFFFFF;
  struct Sample {
    float time;
    std::uint32_t at;  // where its pose begins, or kAway
  };
  struct Track {
    Actor actor;
    std::vector<Sample> samples;
    std::vector<std::uint8_t> data;
  };
  static void StandStill(std::vector<Sample>& to, float at);
  static bool Unpack(const Track& t, std::uint32_t at, std::vector<Matrix>& out);
  std::vector<Track> tracks_;
};
}  // namespace dolly
