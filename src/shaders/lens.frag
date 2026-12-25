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

void main() {
  const float here = Near(uv), own = Circle(here);
  vec3 sum = Lit(uv, own);
  float count = 1.0, angle = 0.0, reached = 0.0;
  if (k.shape > 2.5 && own > 4.0 * k.scale) sum *= 0.25, count = 0.25;
  for (float radius = sqrt(k.grow); radius < k.limit; radius += k.grow / radius) {
    angle += 2.39996323;
    const vec2 to = vec2(cos(angle), sin(angle)) * radius;
    const vec2 at = uv + to * k.texel;
    const float there = Near(at);
    float circle = Circle(there);
    if (there < here) circle = min(circle, own * 2.0);  // what lies behind does not spill over a sharp edge
    const float reach = Reach(to, radius), hit = smoothstep(reach - 0.5, reach + 0.5, circle);
    // An old mirror lens leaves out the middle.
    const float weight = k.shape > 2.5 ? mix(0.25, 1.0, smoothstep(0.45, 0.75, radius / max(circle, 1.0))) : 1.0;
    sum += mix(sum / count, Lit(at, circle), hit) * weight;
    reached += hit * weight;
    count += weight;
  }
  light = vec4(sum / count, clamp(max((own - 0.5) / k.space, reached / count * 4.0), 0.0, 1.0));
}
