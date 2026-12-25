#version 450
#extension GL_GOOGLE_include_directive : require
#include "light.glsl"
// Depth of field: every pixel gathers the light of those around it whose blur circles reach it.
layout(set = 0, binding = 0) uniform sampler2D picture;
layout(set = 0, binding = 1) uniform sampler2D depth;
layout(push_constant) uniform Constants {
  vec2 texel;      // one pixel of the picture
  vec2 unproject;  // 1 / distance = depth * x + y
  float focus;     // metres
  float circle;    // blur circle radius, in pixels, of something endlessly far away
  float limit;     // the largest radius
  float grow;      // how fast the spiral opens
  float space;     // pixels between two samples
  float zone;      // metres before and behind the focus that stay sharp too
  float front, back;  // how much blur what is nearer and what is further away get
  float shape;     // 0 round, 1 six blades, 2 tall, 3 a ring
  float lights;    // how much bright spots stand out
  float scale;     // how many times larger than the window's this picture is
} k;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 light;

float Near(vec2 at) { return max(textureLod(depth, at, 0.0).r * k.unproject.x + k.unproject.y, 1e-5); }  // 1 / distance
float Circle(float near) {
  if (k.zone > 0.0) {
    const float far = 1.0 / near, away = far - k.focus;
    near = 1.0 / (abs(away) <= k.zone ? k.focus : far - sign(away) * k.zone);
  }
  const float blur = k.circle * (1.0 - k.focus * near);
  return min(blur < 0.0 ? -blur * k.front : blur * k.back, k.limit);
}
// How big the circle has to be to reach this far in this direction.
float Reach(vec2 to, float radius) {
  if (k.shape < 0.5 || k.shape > 2.5) return radius;
  if (k.shape > 1.5) return length(to * vec2(1.7, 1.0));
  const float side = 1.04719755, angle = mod(atan(to.y, to.x), side) - side * 0.5;
  return radius * cos(angle) / cos(side * 0.5);
}
vec3 Lit(vec2 at, float circle) {
  const vec3 c = ToLight(textureLod(picture, at, 0.0).rgb);
  return c * (1.0 + k.lights * 5.0 * smoothstep(1.2, 5.0, max(c.r, max(c.g, c.b))) * smoothstep(2.0, 8.0, circle / k.scale));
}

// The samples lie on a sunflower spiral (H. Vogel, 1979), so each stands for a piece of the same size. What the pixel's own circle
// gathers is kept apart from what reaches it from further out. The second lies over the first, as thick as its circle is thin.
void main() {
  const mat2 turn = mat2(-0.73736888, 0.67549029, -0.67549029, -0.73736888);  // the golden angle
  const float here = Near(uv), own = Circle(here), piece = 2.0 * k.grow;
  const bool ring = k.shape > 2.5;
  vec4 mine = vec4(Lit(uv, own), 1.0) * (ring && own > 4.0 * k.scale ? 0.25 : 1.0), over = vec4(0.0);
  const int samples = int(k.limit * k.limit / piece);
  vec2 way = vec2(1.0, 0.0);
  for (int i = 1; i <= samples; ++i) {
    way = turn * way;
    const float radius = sqrt(piece * float(i));
    const vec2 to = way * radius, at = uv + to * k.texel;
    const float there = Near(at), reach = Reach(to, radius);
    // What lies behind is seen through this pixel's circle, so it cannot spread further than that.
    const float circle = there < here ? min(Circle(there), own) : Circle(there);
    float share = clamp(circle - reach + 0.5, 0.0, 1.0);
    if (share == 0.0) continue;
    // An old mirror lens leaves out the middle.
    if (ring) share *= mix(0.25, 1.0, smoothstep(0.45, 0.75, radius / max(circle, 1.0)));
    const vec4 c = vec4(Lit(at, circle), 1.0) * share;
    const float within = clamp(own - reach + 0.5, 0.0, 1.0);
    mine += c * within;
    over += c * (1.0 - within) * min(piece / (circle * circle), 1.0);
  }
  const float thick = min(over.a, 1.0);
  light = vec4(mix(mine.rgb / mine.a, over.rgb / max(over.a, 1e-5), thick), clamp(max((own - 0.5) / k.space, thick * 4.0), 0.0, 1.0));
}
