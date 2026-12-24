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
} k;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 light;

float Near(vec2 at) { return max(textureLod(depth, at, 0.0).r * k.unproject.x + k.unproject.y, 1e-5); }  // 1 / distance
float Circle(float near) { return min(abs(k.circle * (1.0 - k.focus * near)), k.limit); }

void main() {
  const float here = Near(uv), own = Circle(here);
  vec3 sum = ToLight(textureLod(picture, uv, 0.0).rgb);
  float count = 1.0, angle = 0.0, reached = 0.0;
  for (float radius = sqrt(k.grow); radius < k.limit; radius += k.grow / radius) {
    angle += 2.39996323;
    const vec2 at = uv + vec2(cos(angle), sin(angle)) * k.texel * radius;
    const float there = Near(at);
    float circle = Circle(there);
    if (there < here) circle = min(circle, own * 2.0);  // what lies behind does not spill over a sharp edge
    const float hit = smoothstep(radius - 0.5, radius + 0.5, circle);
    sum += mix(sum / count, ToLight(textureLod(picture, at, 0.0).rgb), hit);
    reached += hit;
    count += 1.0;
  }
  light = vec4(sum / count, clamp(max((own - 0.5) / k.space, reached / count * 4.0), 0.0, 1.0));
}
