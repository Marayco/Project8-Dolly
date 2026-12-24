#pragma once
// A recorded line: one full pose of the skater and board for every drawn frame, on the game's own clock.
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "core/math.h"

namespace dolly {
// Rotation rows then position: three axes of a rigid or scaled bone.
struct Matrix {
  float m[12];
};
struct Pose {
  std::vector<Matrix> parts;  // the skater in the world, his bones, then the same for the board
  Vec3 eye;                   // the game's own camera, so a take can be watched the way it was played
  Basis view;
  float fov = 60;
  Vec3 root() const { return parts.empty() ? Vec3{} : Vec3{parts[0].m[9], parts[0].m[10], parts[0].m[11]}; }
};

class Take {
 public:
  std::uint32_t skeleton = 0;  // a fingerprint of the bone names, so a take only plays on the bodies it came from
  void Clear();
  bool Add(double time, const Pose& pose);  // false when time did not move on or the parts changed
  std::size_t frames() const { return times_.size(); }
  std::size_t parts() const { return parts_; }
  double length() const { return times_.empty() ? 0 : times_.back(); }
  double time(std::size_t i) const { return times_[i]; }
  bool At(double time, Pose& out) const;  // blends between the two nearest frames; false when empty
  std::size_t bytes() const { return data_.size() * sizeof(float); }

  bool Save(const std::filesystem::path& file, std::string& problem) const;  // replaces the file only once it is complete
  bool Load(const std::filesystem::path& file, std::string& problem);        // leaves the take alone when it fails

 private:
  std::size_t stride() const { return 3 + 9 + 1 + parts_ * 12; }
  std::vector<double> times_;
  std::vector<float> data_;
  std::size_t parts_ = 0;
};
}  // namespace dolly
