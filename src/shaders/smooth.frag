#version 450
// Smooths the steps along edges, also those the game's own anti-aliasing leaves on leaves and fences.
// After the idea of FXAA by Timothy Lottes (2009), written anew: it follows an edge to both of its ends, and how far the pixel is from the nearer one says how much of the other side belongs in it.
layout(set = 0, binding = 0) uniform sampler2D picture;
layout(push_constant) uniform Constants { vec2 texel; } k;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 colour;
float Bright(vec2 at) { return dot(textureLod(picture, at, 0.0).rgb, vec3(0.299, 0.587, 0.114)); }
void main() {
  const vec3 c = textureLod(picture, uv, 0.0).rgb;
  colour = vec4(c, 1.0);
  const float m = dot(c, vec3(0.299, 0.587, 0.114));
  const float n = Bright(uv - vec2(0.0, k.texel.y)), s = Bright(uv + vec2(0.0, k.texel.y)), w = Bright(uv - vec2(k.texel.x, 0.0)), e = Bright(uv + vec2(k.texel.x, 0.0));
  const float range = max(m, max(max(n, s), max(w, e))) - min(m, min(min(n, s), min(w, e)));
  if (range < max(0.035, 0.11 * max(m, max(max(n, s), max(w, e))))) return;
  const float nw = Bright(uv - k.texel), se = Bright(uv + k.texel), ne = Bright(uv + vec2(k.texel.x, -k.texel.y)), sw = Bright(uv + vec2(-k.texel.x, k.texel.y));
  const float lying = abs(nw + sw - 2.0 * w) + 2.0 * abs(n + s - 2.0 * m) + abs(ne + se - 2.0 * e), standing = abs(nw + ne - 2.0 * n) + 2.0 * abs(w + e - 2.0 * m) + abs(sw + se - 2.0 * s);
  const bool level = lying >= standing;
  // Which of the two sides the step is on.
  const float one = level ? n : w, other = level ? s : e;
  const bool first = abs(one - m) >= abs(other - m);
  const float across = first ? one : other, height = abs(across - m), middle = 0.5 * (across + m);
  const vec2 side = (level ? vec2(0.0, k.texel.y) : vec2(k.texel.x, 0.0)) * (first ? -1.0 : 1.0), along = level ? vec2(k.texel.x, 0.0) : vec2(0.0, k.texel.y);
  const vec2 on = uv + side * 0.5;
  // Read between two pixels, the edge stays at its middle for as long as it goes on.
  float back = 0.0, forth = 0.0, back_end = 0.0, forth_end = 0.0;
  bool back_done = false, forth_done = false;
  float reach = 1.0;
  for (int i = 0; i < 9 && !(back_done && forth_done); ++i) {
    if (!back_done) back = reach, back_end = Bright(on - along * reach) - middle, back_done = abs(back_end) >= height * 0.25;
    if (!forth_done) forth = reach, forth_end = Bright(on + along * reach) - middle, forth_done = abs(forth_end) >= height * 0.25;
    reach += i < 3 ? 1.0 : i < 6 ? 2.0 : 4.0;
  }
  const bool nearer_back = back < forth;
  const float end = nearer_back ? back_end : forth_end, away = min(back, forth);
  float share = (end < 0.0) != (m < middle) ? 0.5 - away / (back + forth) : 0.0;
  // Single bright or dark pixels have no edge to follow.
  const float around = (2.0 * (n + s + w + e) + nw + ne + sw + se) / 12.0, alone = clamp(abs(around - m) / range, 0.0, 1.0);
  const float soft = smoothstep(0.0, 1.0, alone);
  share = max(share, soft * soft * 0.6);
  colour.rgb = textureLod(picture, uv + side * share, 0.0).rgb;
}
