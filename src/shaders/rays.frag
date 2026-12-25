#version 450
#extension GL_GOOGLE_include_directive : require
#include "light.glsl"
// Light that streams from the sun past what stands in front of the sky. A quarter of the size, in two steps: the first gathers with
// wide gaps, the second closes them.
layout(set = 0, binding = 0) uniform sampler2D picture;
layout(set = 0, binding = 1) uniform sampler2D depth;
layout(push_constant) uniform Constants {
  vec2 sun;        // where it is, in the picture or beside it
  vec2 unproject;  // 1 / distance = depth * x + y
  float reach;     // how far the light comes, as a share of the way to the sun
  float sky;       // metres to the far end of what the game draws; its sky is not quite there
  float aspect;
  float second;    // 1 for the second step
} k;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 light;
const int kSamples = 28;
vec3 Sky(vec2 at) {
  if (any(lessThan(at, vec2(0.0))) || any(greaterThan(at, vec2(1.0)))) return vec3(0.0);
  const float near = max(textureLod(depth, at, 0.0).r * k.unproject.x + k.unproject.y, 1e-6);
  const float open = smoothstep(0.62, 0.74, 1.0 / (near * k.sky));
  if (open <= 0.0) return vec3(0.0);
  const vec3 c = ToLight(textureLod(picture, at, 0.0).rgb);
  const vec2 from = (at - k.sun) * vec2(k.aspect, 1.0);
  return min(c, vec3(4.0)) * open * (0.12 + exp(-dot(from, from) * 5.0));
}
void main() {
  const vec2 way = (k.sun - uv) * k.reach;
  vec3 sum = vec3(0.0);
  if (k.second < 0.5) {
    const float start = fract(52.9829189 * fract(dot(floor(gl_FragCoord.xy), vec2(0.06711056, 0.00583715))));
    for (int i = 0; i < kSamples; ++i) {
      const float along = (float(i) + start) / float(kSamples);
      sum += Sky(uv + way * along) * (1.0 - along) * 2.0;
    }
  } else {
    for (int i = 0; i < kSamples; ++i) sum += textureLod(picture, uv + way * ((float(i) + 0.5) / float(kSamples) - 0.5) * 2.0 / float(kSamples), 0.0).rgb;
  }
  light = vec4(sum / float(kSamples), 1.0);
}
