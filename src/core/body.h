#pragma once
// One body at a moment: where it is in the world, then its bones measured from there.
#include <cstddef>

#include "core/math.h"

namespace dolly {
// Rotation rows then position: three axes of a rigid or scaled bone.
struct Matrix {
  float m[12];
};
bool Finite(const Matrix& m);  // twelve real numbers
// The moment t (0 to 1) of the way between two frames next to each other.
void BlendBody(const Matrix* a, const Matrix* b, std::size_t parts, float t, float seconds, Matrix* out);
bool Jumped(Vec3 a, Vec3 b, float seconds);  // further than anything here travels in that time
}  // namespace dolly
