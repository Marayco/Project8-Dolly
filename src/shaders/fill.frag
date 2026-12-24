#version 450
// The gathered blur has gaps between its samples, which show as dots around bright spots. This closes them.
layout(set = 0, binding = 0) uniform sampler2D picture;  // light, and how much of this has to happen here
layout(push_constant) uniform Constants {
  vec2 texel;
  float space;  // pixels between two samples of the blur
} k;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 light;
void main() {
  const vec4 here = textureLod(picture, uv, 0.0);
  vec3 sum = here.rgb;
  float whole = 1.0;
  if (here.a > 0.0)
    for (int y = -2; y <= 2; ++y)
      for (int x = -2; x <= 2; ++x) {
        const vec4 there = textureLod(picture, uv + vec2(x, y) * k.texel * k.space * 0.25 * here.a, 0.0);
        const float weight = min(1.0, there.a * 4.0 + 0.02);  // what is sharp stays out
        sum += there.rgb * weight;
        whole += weight;
      }
  light = vec4(sum / whole, 1.0);
}
