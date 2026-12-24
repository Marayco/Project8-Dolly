#pragma once
// One undo for everything: the camera path keeps its own steps, and this remembers in which order those and the look's were made.
#include <cstddef>
#include <utility>
#include <vector>

namespace dolly {
enum class Step { None, Path, Look };

template <class Look>
class History {
 public:
  // Once a frame. While the mouse is held a slider is still on its way, and the whole drag becomes one step.
  void Watch(const Look& look, unsigned path_steps, bool held) {
    if (!started_) started_ = true, last_ = look, path_ = path_steps;
    if (path_steps - path_ > kMost) path_ = path_steps;  // not the path it was
    for (; path_ != path_steps; ++path_) Add({Step::Path, {}});
    if (!held && !(look == last_)) Add({Step::Look, last_}), last_ = look;
  }
  // `path` takes the path's own step and says whether there was one. `look` is changed when the step was the look's.
  template <class PathStep>
  Step Undo(Look& look, PathStep path) { return Go(undo_, redo_, look, path); }
  template <class PathStep>
  Step Redo(Look& look, PathStep path) { return Go(redo_, undo_, look, path); }

  // The look that came of an undo, when it could not be had back whole. Without this it would count as a new change.
  void Settle(const Look& look) { last_ = look; }

 private:
  struct Entry {
    Step kind;
    Look look;
  };
  static constexpr std::size_t kMost = 400;
  void Add(Entry e) {
    undo_.push_back(std::move(e));
    if (undo_.size() > kMost) undo_.erase(undo_.begin());
    redo_.clear();
  }
  template <class PathStep>
  Step Go(std::vector<Entry>& from, std::vector<Entry>& to, Look& look, PathStep path) {
    while (!from.empty()) {
      Entry e = std::move(from.back());
      from.pop_back();
      if (e.kind == Step::Path && !path()) continue;  // older than what the path still remembers
      if (e.kind == Step::Look) std::swap(e.look, look), last_ = look;
      const Step kind = e.kind;
      to.push_back(std::move(e));
      return kind;
    }
    return Step::None;
  }
  std::vector<Entry> undo_, redo_;
  Look last_{};
  unsigned path_ = 0;
  bool started_ = false;
};
}  // namespace dolly
