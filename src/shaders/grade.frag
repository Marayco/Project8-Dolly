#version 450
#extension GL_GOOGLE_include_directive : require
#include "light.glsl"
// Colour, and what a lens and film add. With everything at its usual value the picture comes out as it went in.
layout(set = 0, binding = 0) uniform sampler2D picture;
layout(set = 0, binding = 1) uniform sampler2D glow;
layout(set = 0, binding = 2) uniform sampler3D lut;
layout(push_constant) uniform Constants {
  vec4 balance;  // red, green and blue light, exposure included; w: 1 when the source is still stored for a screen
  vec4 lift;     // w: contrast
  vec4 gamma;    // w: saturation
  vec4 gain;     // w: how much of the lookup table
  float lut_size, vignette, grain, bloom;
  float seed, bars, shoulder, aspect;  // bars: the shape of the film, or 0; shoulder: the brightest there is
  float crisp;                         // sharpening
} k;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 colour;

// After "Hash without Sine", copyright (c) 2014 David Hoskins, MIT licence. See THIRD_PARTY_NOTICES.md.
float Noise(vec2 p, float seed) {
  vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973) + seed);
  q += dot(q, q.yzx + 33.33);
  return fract((q.x + q.y) * q.z);
}
vec3 Shown(ivec2 at) {
  const vec3 c = texelFetch(picture, clamp(at, ivec2(0), textureSize(picture, 0) - 1), 0).rgb;
  return k.balance.w > 0.5 ? c : FromLight(c);
}
// Stronger where the picture is soft and weaker where it already has an edge, so nothing gets a bright outline.
// After AMD FidelityFX Contrast Adaptive Sharpening, copyright (c) 2017-2019 Advanced Micro Devices, Inc., MIT licence. See THIRD_PARTY_NOTICES.md.
vec3 Crisp(ivec2 at) {
  const vec3 c = Shown(at), n = Shown(at + ivec2(0, -1)), s = Shown(at + ivec2(0, 1)), w = Shown(at + ivec2(-1, 0)), e = Shown(at + ivec2(1, 0));
  const vec3 low = min(c, min(min(n, s), min(w, e))), high = max(c, max(max(n, s), max(w, e)));
  const vec3 how = sqrt(clamp(min(low, 1.0 - high) / max(high, 1e-3), 0.0, 1.0));
  const float weight = -how.g * mix(0.0, 0.2, k.crisp);
  return clamp((c + (n + s + w + e) * weight) / (1.0 + 4.0 * weight), 0.0, 1.0);
}
void main() {
  vec3 c = textureLod(picture, uv, 0.0).rgb;
  if (k.crisp > 0.0) {
    c = Crisp(ivec2(gl_FragCoord.xy));
    if (k.balance.w < 0.5) c = ToLight(c);
  }
  const vec3 glowing = k.bloom > 0.0 ? textureLod(glow, uv, 0.0).rgb * k.bloom : vec3(0.0);
  if (k.balance.w > 0.5) c = ToLight(c);
  c = FromLight(c + glowing);
  if (k.balance.rgb != vec3(1.0)) c = pow(pow(c, vec3(2.2)) * k.balance.rgb, vec3(1.0 / 2.2));
  c = c * (1.0 + k.gain.rgb) + k.lift.rgb * (1.0 - c);
  if (k.shoulder > 1.001) {  // bright parts bend instead of clipping, and white stays white
    const vec3 x = max(c - 0.8, 0.0) / 0.2;
    const float w = (k.shoulder - 0.8) / 0.2;
    c = min(c, 0.8) + 0.2 * x * (1.0 + x / (w * w)) / (1.0 + x);
  }
  c = pow(max(c, 0.0), 1.0 / (1.0 + k.gamma.rgb));
  c = (c - 0.45) * (1.0 + k.lift.w) + 0.45;
  c = clamp(mix(vec3(dot(c, vec3(0.2126, 0.7152, 0.0722))), c, 1.0 + k.gamma.w), 0.0, 1.0);
  if (k.gain.w > 0.0) c = mix(c, textureLod(lut, (c * (k.lut_size - 1.0) + 0.5) / k.lut_size, 0.0).rgb, k.gain.w);
  const vec2 from = (uv - 0.5) * vec2(k.aspect, 1.0) / length(vec2(k.aspect, 1.0)) * 2.0;
  c *= mix(1.0, 1.0 - smoothstep(0.25, 1.15, length(from)), k.vignette);
  if (k.grain > 0.0) {
    const float bright = dot(c, vec3(0.2126, 0.7152, 0.0722));
    const float n = Noise(gl_FragCoord.xy, k.seed) + Noise(gl_FragCoord.xy + 71.7, k.seed) - 1.0;
    c += n * k.grain * 0.16 * (1.0 - 0.6 * bright);
  }
  if (k.bars > 0.0) {
    const vec2 seen = k.bars > k.aspect ? vec2(1.0, k.aspect / k.bars) : vec2(k.bars / k.aspect, 1.0);
    if (any(greaterThan(abs(uv - 0.5) * 2.0, seen))) c = vec3(0.0);
    else c += (Noise(gl_FragCoord.xy + 13.1, k.seed) - 0.5) / 255.0;
  } else {
    c += (Noise(gl_FragCoord.xy + 13.1, k.seed) - 0.5) / 255.0;  // or slow gradients would show steps
  }
  colour = vec4(c, 1.0);
}
