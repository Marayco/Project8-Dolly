#version 450
#extension GL_GOOGLE_include_directive : require
#include "light.glsl"
// Bloom. First the bright parts, a quarter of the size; then a wide blur, once across and once down.
layout(set = 0, binding = 0) uniform sampler2D picture;
layout(push_constant) uniform Constants {
  vec2 texel;  // of what is read
  vec2 along;  // the direction of the blur; none for the first step
  float stored;  // 1 when the source is still stored for a screen
} k;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 light;
vec3 Read(vec2 at) {
  const vec3 c = textureLod(picture, at, 0.0).rgb;
  return k.stored > 0.5 ? ToLight(c) : c;
}
void main() {
  vec3 sum = vec3(0.0);
  if (k.along == vec2(0.0)) {
    for (int y = 0; y < 2; ++y)
      for (int x = 0; x < 2; ++x) {
        const vec3 c = Read(uv + (vec2(x, y) * 2.0 - 1.0) * k.texel);
        const float bright = max(c.r, max(c.g, c.b));
        sum += c * smoothstep(0.35, 2.2, bright) * 0.25;
      }
  } else {
    float whole = 0.0;
    for (int i = -14; i <= 14; ++i) {
      const float weight = exp(-0.5 * float(i * i) / 36.0);
      sum += Read(uv + k.along * k.texel * float(i)) * weight;
      whole += weight;
    }
    sum /= whole;
  }
  light = vec4(sum, 1.0);
}
