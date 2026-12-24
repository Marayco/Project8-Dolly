#version 450
// What Dolly adds to the world by its distance: shade in the corners, and fog that takes over what is further away.
layout(set = 0, binding = 0) uniform sampler2D picture;
layout(set = 0, binding = 1) uniform sampler2D depth;
layout(set = 0, binding = 2) uniform sampler2D shade;
layout(push_constant) uniform Constants {
  vec4 colour;     // w: how much fog there is at most
  vec2 unproject;  // 1 / distance = depth * x + y
  vec2 wide;       // tangents of half the field of view, across and down
  float reach;     // metres to where nearly all of the fog is there
  float shaded;    // how much of the shade
} k;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 colour;
void main() {
  vec3 c = pow(textureLod(picture, uv, 0.0).rgb, vec3(2.2));
  const float near = max(textureLod(depth, uv, 0.0).r * k.unproject.x + k.unproject.y, 1e-5);
  if (k.shaded > 0.0) {
    // Smoothed over the pattern it was made with, but not across an edge.
    const vec2 texel = 1.0 / vec2(textureSize(shade, 0));
    float sum = 0.0, whole = 0.0;
    for (int y = 0; y < 4; ++y)
      for (int x = 0; x < 4; ++x) {
        const vec2 s = textureLod(shade, uv + (vec2(x, y) - 1.5) * texel, 0.0).rg;
        const float weight = 1.0 / (1e-3 + abs(s.g / near - 1.0) * 12.0);
        sum += s.r * weight;
        whole += weight;
      }
    float open = mix(1.0, sum / whole, k.shaded);
    // What is bright gets its light from somewhere else, and the game's own numbers are white.
    const float bright = dot(c, vec3(0.2126, 0.7152, 0.0722));
    open = mix(open, 1.0, smoothstep(0.45, 0.95, bright));
    // Light also comes back from what is around, in its own colour, so coloured things do not go grey.
    // The curve is from "Practical Realtime Strategies for Accurate Indirect Occlusion" by Jorge Jimenez and others (2016).
    const vec3 own = min(c * 1.6, 0.9);
    c *= max(vec3(open), ((open * (2.0404 * own - 0.3324) + (0.6417 - 4.7951 * own)) * open + (2.7552 * own + 0.6903)) * open);
  }
  if (k.colour.w > 0.0) {
    const float far = length(vec3((uv * 2.0 - 1.0) * k.wide, 1.0)) / near;  // from the lens, so turning the camera changes nothing
    c = mix(c, pow(k.colour.rgb, vec3(2.2)), k.colour.w * (1.0 - exp(-2.3 * far / k.reach)));
  }
  colour = vec4(pow(max(c, 0.0), vec3(1.0 / 2.2)), 1.0);
}
