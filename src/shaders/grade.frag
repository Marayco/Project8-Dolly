#version 450
#extension GL_GOOGLE_include_directive : require
#include "light.glsl"
// Colour, and what a lens and film add. With everything at its usual value the picture comes out as it went in.
layout(set = 0, binding = 0) uniform sampler2D picture;
layout(set = 0, binding = 1) uniform sampler2D glow;  // alpha: how bright the picture is around here
layout(set = 0, binding = 2) uniform sampler3D lut;
layout(set = 0, binding = 3) uniform sampler2D wide_glow;
layout(set = 0, binding = 4) uniform sampler2D rays;
layout(push_constant) uniform Constants {
  vec4 balance;  // red, green and blue light, exposure included; w: 1 when the source is still stored for a screen
  vec4 lift;     // w: contrast
  vec4 gamma;    // w: saturation
  vec4 gain;     // w: how much of the lookup table
  float bloom, seed, bars, shoulder;  // bars: the shape of the film, or 0; shoulder: the brightest there is
  // Two numbers from -1 to 1 in each.
  uint vignette;  // how much, how big
  uint grain;     // how much, how coarse
  uint clear;     // sharpening, flat colours made even
  uint glows;     // how much of the glow reaches far, the red edge film gives to lights
  uint tones;     // vibrance, shadows against highlights
  uint lens;      // colours apart, lines bent
  uint more;      // clarity, rays
  float scale;    // how many times larger than the window's this picture is
} k;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 colour;
const vec3 kEye = vec3(0.2126, 0.7152, 0.0722);

// After "Hash without Sine", copyright (c) 2014 David Hoskins, MIT licence. See THIRD_PARTY_NOTICES.md.
float Noise(vec2 p, float seed) {
  vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973) + seed);
  q += dot(q, q.yzx + 33.33);
  return fract((q.x + q.y) * q.z);
}
float Two(vec2 p) { return Noise(p, k.seed) + Noise(p + 71.7, k.seed) - 1.0; }
float Grain(float size) {
  if (size < 1.01) return Two(gl_FragCoord.xy);
  const vec2 p = gl_FragCoord.xy / size, at = floor(p), in_ = p - at, f = in_ * in_ * (3.0 - 2.0 * in_);
  return 1.35 * mix(mix(Two(at), Two(at + vec2(1, 0)), f.x), mix(Two(at + vec2(0, 1)), Two(at + vec2(1, 1)), f.x), f.y);
}
vec3 Shown(vec2 at) {
  const vec3 c = textureLod(picture, at, 0.0).rgb;
  return k.balance.w > 0.5 ? c : FromLight(c);
}
// Stronger where the picture is soft and weaker where it already has an edge, so nothing gets a bright outline.
// After AMD FidelityFX Contrast Adaptive Sharpening, copyright (c) 2017-2019 Advanced Micro Devices, Inc., MIT licence. See THIRD_PARTY_NOTICES.md.
vec3 Crisp(vec2 at, vec2 texel, float much) {
  const vec3 c = Shown(at), n = Shown(at - vec2(0.0, texel.y)), s = Shown(at + vec2(0.0, texel.y)), w = Shown(at - vec2(texel.x, 0.0)), e = Shown(at + vec2(texel.x, 0.0));
  const vec3 low = min(c, min(min(n, s), min(w, e))), high = max(c, max(max(n, s), max(w, e)));
  const vec3 how = sqrt(clamp(min(low, 1.0 - high) / max(high, 1e-3), 0.0, 1.0));
  const float weight = -how.g * mix(0.0, 0.2, much);
  return clamp((c + (n + s + w + e) * weight) / (1.0 + 4.0 * weight), 0.0, 1.0);
}
void main() {
  const vec2 texel = 1.0 / vec2(textureSize(picture, 0));
  const float aspect = texel.y / texel.x;
  const vec2 vignette = unpackSnorm2x16(k.vignette), grain = unpackSnorm2x16(k.grain), clear = unpackSnorm2x16(k.clear), glows = unpackSnorm2x16(k.glows), tones = unpackSnorm2x16(k.tones),
             lens = unpackSnorm2x16(k.lens), more = unpackSnorm2x16(k.more);
  const vec2 out_ = (uv - 0.5) * vec2(aspect, 1.0) / length(vec2(aspect, 1.0)) * 2.0;  // 1 long in the corners
  const float away = dot(out_, out_);
  vec2 at = uv;
  if (lens.y != 0.0) {  // the corners stay in the corners, or the top and bottom at the edge: never anything from outside
    const float bend = lens.y * 0.32;
    at = 0.5 + (uv - 0.5) * (1.0 + bend * away) / (1.0 + bend * (bend > 0.0 ? 1.0 : 1.0 / (aspect * aspect + 1.0)));
  }
  vec3 c = clear.x > 0.0 ? Crisp(at, texel, clear.x) : Shown(at);
  if (lens.x > 0.0) {  // red a little further out than blue, with all the colours between them
    vec3 spread = vec3(0.0), whole = vec3(0.0);
    for (int i = -4; i <= 4; ++i) {
      const float t = float(i) / 4.0;
      const vec3 weight = max(vec3(t, 1.0 - 2.0 * abs(t), -t), 0.0);
      spread += Shown(0.5 + (at - 0.5) * (1.0 + t * 0.014 * lens.x * away)) * weight;
      whole += weight;
    }
    c = clamp(c + spread / whole - Shown(at), 0.0, 1.0);
  }
  if (clear.y > 0.0) {  // where the picture is all but even, its last small steps go
    const float turn = Noise(gl_FragCoord.xy, 0.0) * 6.2831853;
    vec3 sum = vec3(0.0);
    float most = 0.0;
    for (int i = 0; i < 8; ++i) {
      const float angle = turn + float(i) * 0.78539816;
      const vec3 there = Shown(at + vec2(cos(angle), sin(angle)) * texel * k.scale * (i % 2 == 0 ? 7.0 : 15.0));
      const vec3 apart = abs(there - c);
      sum += there;
      most = max(most, max(apart.r, max(apart.g, apart.b)));
    }
    c = mix(c, sum / 8.0, clear.y * (1.0 - smoothstep(1.6 / 255.0, 3.4 / 255.0, most)));
  }
  const vec4 near = k.bloom > 0.0 || more.x != 0.0 || glows.y > 0.0 ? textureLod(glow, at, 0.0) : vec4(0.0);
  if (more.x != 0.0) {  // more or less of what sets a place apart from its surroundings; a hard edge is left alone, or it would shine
    const float bright = dot(c, kEye), apart = bright - near.a, part = apart * exp(-apart * apart * 14.0) * 4.0 * bright * (1.0 - bright);
    c = clamp(c * (1.0 + (more.x > 0.0 ? 1.5 : 0.9) * more.x * part / max(bright, 0.02)), 0.0, 1.0);
  }
  vec3 added = vec3(0.0);
  if (k.bloom > 0.0) added += (glows.x > 0.0 ? mix(near.rgb, textureLod(wide_glow, at, 0.0).rgb, glows.x) : near.rgb) * k.bloom;
  if (glows.y > 0.0) {  // only where the glow is brighter than the place itself: around a light, not all over a bright sky
    const vec3 own = ToLight(c);
    added += clamp(max(near.r, max(near.g, near.b)) - max(own.r, max(own.g, own.b)), 0.0, 1.5) * glows.y * vec3(0.15, 0.028, 0.006);
  }
  if (more.y > 0.0) added += textureLod(rays, at, 0.0).rgb * more.y;
  if (added != vec3(0.0)) c = FromLight(ToLight(c) + added);
  if (k.balance.rgb != vec3(1.0)) c = pow(pow(c, vec3(2.2)) * k.balance.rgb, vec3(1.0 / 2.2));
  c = c * (1.0 + k.gain.rgb) + k.lift.rgb * (1.0 - c);
  if (k.shoulder > 1.001) {  // bright parts bend instead of clipping, and white stays white
    const vec3 x = max(c - 0.8, 0.0) / 0.2;
    const float w = (k.shoulder - 0.8) / 0.2;
    c = min(c, 0.8) + 0.2 * x * (1.0 + x / (w * w)) / (1.0 + x);
  }
  c = pow(max(c, 0.0), 1.0 / (1.0 + k.gamma.rgb));
  c = (c - 0.45) * (1.0 + k.lift.w) + 0.45;
  c = clamp(mix(vec3(dot(c, kEye)), c, 1.0 + k.gamma.w), 0.0, 1.0);
  if (tones.x != 0.0) {  // the paler a colour is, the more it changes
    const float strong = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
    c = clamp(mix(vec3(dot(c, kEye)), c, 1.0 + tones.x * (tones.x > 0.0 ? 1.1 : 0.9) * (1.0 - strong)), 0.0, 1.0);
  }
  if (tones.y != 0.0) {  // one way blue-green shadows and orange highlights, the other way round; black and white stay
    const float bright = dot(c, kEye), low = smoothstep(0.0, 0.2, bright) * (1.0 - bright) * (1.0 - bright), high = bright * bright * (1.0 - smoothstep(0.8, 1.0, bright));
    c = clamp(c + tones.y * (low * vec3(-0.16, 0.02, 0.15) + high * vec3(0.19, 0.03, -0.17)), 0.0, 1.0);
  }
  if (k.gain.w > 0.0) {
    const float size = float(textureSize(lut, 0).x);
    c = mix(c, textureLod(lut, (c * (size - 1.0) + 0.5) / size, 0.0).rgb, k.gain.w);
  }
  if (vignette.x > 0.0) c *= mix(1.0, 1.0 - smoothstep(0.25 + 0.45 * vignette.y, 1.15 + 0.3 * vignette.y, sqrt(away)), vignette.x);
  if (grain.x > 0.0) c += Grain(k.scale * (1.0 + 2.5 * grain.y)) * grain.x * 0.16 * (1.0 - 0.6 * dot(c, kEye));
  const vec2 seen = k.bars <= 0.0 ? vec2(1.0) : k.bars > aspect ? vec2(1.0, aspect / k.bars) : vec2(k.bars / aspect, 1.0);
  if (any(greaterThan(abs(uv - 0.5) * 2.0, seen))) c = vec3(0.0);
  else c += (Noise(gl_FragCoord.xy + 13.1, k.seed) - 0.5) / 255.0;  // or slow gradients would show steps
  colour = vec4(c, 1.0);
}
