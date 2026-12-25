#pragma once
// The part of a take that the timeline shows, in seconds.
#include <algorithm>

namespace dolly {
struct Span {
  static constexpr double kLeast = 0.25;
  double from = 0, to = 0;

  double size() const { return to - from; }
  double At(double part) const { return from + part * size(); }  // 0 is the left end and 1 the right
  double Part(double time) const { return size() > 0 ? (time - from) / size() : 0; }
  bool Holds(double time) const { return time >= from - 1e-6 && time <= to + 1e-6; }
  bool Whole(double length) const { return size() >= length - 1e-6; }

  void Move(double by, double length) {
    const double size = std::min(to - from, length);
    from = std::clamp(from + by, 0.0, length - size);
    to = from + size;
  }
  // Shows as much time as before times the factor, with this time at that part of the timeline. The ends of the take stay the ends.
  void Zoom(double factor, double time, double part, double length) {
    const double now = std::clamp(size() * factor, std::min(kLeast, length), length);
    from = time - part * now;
    to = from + now;
    Move(0, length);
  }
  // Turns the page for a time that is not on it, with most of the new page still to come.
  void Show(double time, double length) {
    if (!Holds(time)) Move(time - At(time > to ? 0.1 : 0.9), length);
  }
};
}  // namespace dolly
