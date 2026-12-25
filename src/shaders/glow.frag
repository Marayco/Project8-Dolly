#version 450
#extension GL_GOOGLE_include_directive : require
#include "light.glsl"
// Bloom. First the bright parts, a quarter of the size; then a wide blur, once across and once down. The same again, smaller, for
// light that reaches further. How bright the whole picture is there comes along in alpha.
layout(set = 0, binding = 0) uniform sampler2D picture;
layout(push_constant) uniform Constants {
  vec2 texel;  // of what is read
  vec2 along;  // the direction of the blur; none for the first step
  vec4 tint;   // w: 1 when the source is still stored for a screen
  vec2 from;   // where light begins to glow, and where all of it does; both 0 to take it as it is
} k;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 light;
void main() {
  vec4 sum = vec4(0.0);
  if (k.along == vec2(0.0)) {
    for (int y = 0; y < 2; ++y)
      for (int x = 0; x < 2; ++x) {
        vec4 c = textureLod(picture, uv + (vec2(x, y) * 2.0 - 1.0) * k.texel, 0.0);
        if (k.from.y > 0.0) {
          const vec3 shown = k.tint.w > 0.5 ? c.rgb : FromLight(c.rgb);
          if (k.tint.w > 0.5) c.rgb = ToLight(c.rgb);
          c = vec4(c.rgb * k.tint.rgb * smoothstep(k.from.x, k.from.y, max(c.r, max(c.g, c.b))), dot(shown, vec3(0.2126, 0.7152, 0.0722)));
        }
        sum += c * 0.25;
      }
  } else {
    float whole = 0.0;
    for (int i = -14; i <= 14; ++i) {
      const float weight = exp(-0.5 * float(i * i) / 36.0);
      sum += textureLod(picture, uv + k.along * k.texel * float(i), 0.0) * weight;
      whole += weight;
    }
    sum /= whole;
  }
  light = sum;
}
