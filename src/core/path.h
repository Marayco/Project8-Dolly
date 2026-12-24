#pragma once
// The camera timeline: keys, easing and the smooth path through them. No game code, so it can be tested alone.
#include <string>
#include <vector>

#include "core/math.h"

namespace dolly {
struct Quat {
  float x = 0, y = 0, z = 0, w = 1;
};
Quat ToQuat(const Basis& b);
Basis ToBasis(Quat q);
Quat Slerp(Quat a, Quat b, float t);

enum class Ease { Smooth, Linear, In, Out, InOut, Hold };  // how the camera leaves a key
enum class Aim { Free, LookAt };
enum class Frame { World, Follow };  // Follow: positions are offsets from the skater

struct Key {
  double time = 0;  // seconds on the take
  Vec3 position;
  Angles angles;    // roll adds up past a full turn
  float fov = 60;
  Ease ease = Ease::Smooth;
  float focus = 0;  // metres, or 0 for what the look says
};
struct Sample {
  Vec3 position;
  Basis basis;
  float fov = 60;
  float focus = 0, focus_next = 0, focus_share = 0;  // the two keys around, and how far it is from one to the other
};

struct Rules {
  Aim aim = Aim::Free;
  Frame frame = Frame::World;
  Vec3 look_offset{0, 1, 0};  // metres above the skater's origin
};

class Path {
 public:
  const Rules& rules() const { return state_.rules; }
  const std::vector<Key>& keys() const { return state_.keys; }
  // Puts a key at its time, replacing one within a hundredth of a second. Returns its index.
  int Set(const Key& key);
  bool Remove(int index);
  bool Move(int index, double time);  // false when that would land on another key
  bool Edit(int index, const Key& key);
  void Clear();
  void Change(const Rules& rules, std::vector<Key> keys);  // both at once, as one step to undo
  bool Evaluate(double time, Vec3 skater, Sample& out) const;  // false without keys

  unsigned steps() const { return steps_; }  // how many changes there were, not counting undo and redo
  bool Undo();
  bool Redo();

  std::string Save() const;
  bool Load(const std::string& text, std::string& problem);  // leaves the path alone when it fails

 private:
  struct State {
    Rules rules;
    std::vector<Key> keys;
  };
  void Remember();
  State state_;
  std::vector<State> undo_, redo_;
  unsigned steps_ = 0;
};
}  // namespace dolly
