#version 450
// Where little of the sky's light gets to: corners, under rails and cars, where feet meet the ground. Half the picture's size.
layout(set = 0, binding = 1) uniform sampler2D depth;
layout(push_constant) uniform Constants {
  vec2 unproject;  // 1 / distance = depth * x + y
  vec2 wide;       // tangents of half the field of view, across and down
  vec2 texel;      // one pixel of the depth picture
} k;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 shade;  // how open it is, and 1 / distance

float Near(vec2 at) { return max(textureLod(depth, at, 0.0).r * k.unproject.x + k.unproject.y, 1e-5); }
vec3 Point(vec2 at) { return vec3((at * 2.0 - 1.0) * k.wide, 1.0) / Near(at); }
// The nearer of two neighbours belongs to the same surface.
vec3 Slope(vec3 p, vec2 step) {
  const vec3 a = Point(uv + step) - p, b = p - Point(uv - step);
  return abs(a.z) < abs(b.z) ? a : b;
}
void main() {
  const vec3 p = Point(uv);
  shade = vec4(1.0, 1.0 / p.z, 0.0, 1.0);
  const float far = smoothstep(45.0, 90.0, p.z);
  if (far >= 1.0) return;
  vec3 normal = normalize(cross(Slope(p, vec2(k.texel.x * 2.0, 0.0)), Slope(p, vec2(0.0, k.texel.y * 2.0))));
  if (dot(normal, p) > 0.0) normal = -normal;
  // Another turn for every pixel: interleaved gradient noise, a formula by Jorge Jimenez (2014).
  const float turn = fract(52.9829189 * fract(dot(floor(gl_FragCoord.xy), vec2(0.06711056, 0.00583715)))) * 6.2831853;
  float open = 1.0;
  // Once for creases and once for the shade of bigger things.
  for (int size = 0; size < 2; ++size) {
    const float reach = size == 0 ? 0.35 : 1.6;
    const vec2 radius = min(vec2(reach) / (p.z * 2.0 * k.wide), vec2(0.16 * k.wide.y / k.wide.x, 0.16));
    float sum = 0.0;
    for (int i = 0; i < 12; ++i) {
      const float along = (float(i) + 0.5) / 12.0, angle = turn + float(i) * 2.39996323;
      const vec3 to = Point(uv + vec2(cos(angle), sin(angle)) * sqrt(along) * radius) - p;
      const float squared = dot(to, to), falls = max(1.0 - squared / (reach * reach), 0.0);
      sum += falls * max(dot(to, normal) - 0.012 * reach - 0.0015 * p.z, 0.0) / sqrt(squared + 1e-4);
    }
    open *= clamp(1.0 - sum / 12.0 * (size == 0 ? 1.9 : 1.6), 0.0, 1.0);
  }
  shade.r = mix(open, 1.0, far);
}
