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
  // On a smooth curve through the frames around it, with what the game did in one frame and nobody could spread over a few more;
  // false when empty.
  bool At(double time, Pose& out) const;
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
  // The game stops a skater for one frame as he jumps, and puts his board higher as he loses it. That goes by at full speed and
  // is a jolt in slow motion.
  struct Mend {
    std::size_t frame;  // the last one before it
    Vec3 back;          // how far it put him from where he was going
    float turn;         // and by how much, seen from above
    bool board;         // only the board
  };
  void Study() const;  // finds the joints, and what to mend
  Matrix Base(std::size_t frame, std::size_t part) const;
  std::size_t split() const { return board && board < parts_ ? board : parts_; }
  const Matrix* pose(std::size_t frame) const { return reinterpret_cast<const Matrix*>(&data_[frame * stride() + 13]); }
  std::size_t stride() const { return 3 + 9 + 1 + parts_ * 12; }
  std::vector<double> times_;
  std::vector<float> data_;
  std::vector<std::uint8_t> marks_;  // for each frame, whether the board was hidden
  std::size_t parts_ = 0;
  mutable std::vector<Joint> joints_;
  mutable std::vector<Mend> mends_;
  mutable std::vector<std::size_t> half_turns_;  // the first frames with the board the other way round, then back, and so on
  mutable std::size_t studied_ = 0, studied_board_ = 0;  // the frames there were, and where the board began
};
}  // namespace dolly
