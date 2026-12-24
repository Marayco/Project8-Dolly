#version 450
// Fog of Dolly's own: what is further away takes on its colour.
layout(set = 0, binding = 0) uniform sampler2D picture;
layout(set = 0, binding = 1) uniform sampler2D depth;
layout(push_constant) uniform Constants {
  vec4 colour;     // w: how much of it there is at most
  vec2 unproject;  // 1 / distance = depth * x + y
  vec2 wide;       // tangents of half the field of view, across and down
  float reach;     // metres to where nearly all of it is there
} k;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 colour;
void main() {
  const vec3 c = pow(textureLod(picture, uv, 0.0).rgb, vec3(2.2));
  const float along = 1.0 / max(textureLod(depth, uv, 0.0).r * k.unproject.x + k.unproject.y, 1e-5);
  const float far = along * length(vec3((uv * 2.0 - 1.0) * k.wide, 1.0));  // from the lens, so turning the camera changes nothing
  colour = vec4(pow(mix(c, pow(k.colour.rgb, vec3(2.2)), k.colour.w * (1.0 - exp(-2.3 * far / k.reach))), vec3(1.0 / 2.2)), 1.0);
}
