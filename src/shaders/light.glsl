// The finished picture is stored for a screen. Blur has to add up light instead, and very bright spots have to count for more than
// the picture can say, or they would turn grey. ToLight and FromLight undo each other exactly.
const float kTop = 1.12;
vec3 ToLight(vec3 c) {
  c = pow(clamp(c, 0.0, 1.0), vec3(2.2));
  return c / (kTop - max(c.r, max(c.g, c.b)));
}
vec3 FromLight(vec3 c) { return pow(max(c * kTop / (1.0 + max(c.r, max(c.g, c.b))), 0.0), vec3(1.0 / 2.2)); }
