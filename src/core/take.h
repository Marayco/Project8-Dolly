#pragma once
// A recorded line: one full pose of the skater and board for every drawn frame, on the game's own clock.
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "core/cast.h"

namespace dolly {
struct Pose {
  std::vector<Matrix> parts;  // the skater in the world, his bones, then the same for the board
  Vec3 eye;                   // the game's own camera, so a take can be watched the way it was played
  Basis view;
  float fov = 60;
  bool board_hidden = false;  // while he falls the game puts another board in its place
  Vec3 root() const { return parts.empty() ? Vec3{} : Vec3{parts[0].m[9], parts[0].m[10], parts[0].m[11]}; }
};

class Take {
 public:
  std::uint32_t skeleton = 0;  // a fingerprint of the bone names, so a take only plays on the bodies it came from
  std::size_t board = 0;       // where the parts of the board begin; 0 when that is not known
  Cast cast;                   // everyone else; empty in takes from before Dolly recorded them
  bool peopled = false;        // whether it was recorded with everyone else at all
  std::string place;           // the game's own name for where it was recorded; empty when that is not known
  std::uint32_t skater = 0;    // the game's own name for who skated it, as a checksum; 0 when that is not known
  void Clear();
  bool Add(double time, const Pose& pose);  // false when time did not move on or the parts changed
  // Takes from before that was recorded leave the board hanging where he fell. It is the only time it does not move with him.
  void GuessBoard();
  std::size_t frames() const { return times_.size(); }
  std::size_t parts() const { return parts_; }
  double length() const { return times_.empty() ? 0 : times_.back(); }
  double time(std::size_t i) const { return times_[i]; }
  bool At(double time, Pose& out) const;  // blends between the two nearest frames; false when empty
  std::size_t bytes() const { return data_.size() * sizeof(float) + cast.bytes(); }

  bool Save(const std::filesystem::path& file, std::string& problem) const;  // replaces the file only once it is complete
  bool Load(const std::filesystem::path& file, std::string& problem);        // leaves the take alone when it fails
  struct Label {
    double seconds = 0;
    std::string place;
    std::uint32_t skater = 0;
  };
  static bool Peek(const std::filesystem::path& file, Label& out);  // reads only what a list of takes shows

 private:
  std::size_t stride() const { return 3 + 9 + 1 + parts_ * 12; }
  std::vector<double> times_;
  std::vector<float> data_;
  std::vector<std::uint8_t> marks_;  // for each frame, whether the board was hidden
  std::size_t parts_ = 0;
};
}  // namespace dolly
