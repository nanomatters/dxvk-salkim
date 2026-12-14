#version 450

#extension GL_GOOGLE_include_directive : enable

#include "dxvk_present_common.glsl"

layout(location = 0) out vec4 o_color;

void main() {
  // Map destination pixel centers to source texel centers on each axis.
  vec2 scale = vec2(src_extent) / vec2(dst_extent);
  vec2 coord = (gl_FragCoord.xy - vec2(dst_offset)) * scale - 0.5f;
  coord = clamp(coord, vec2(0.0f), vec2(src_extent - 1));

  ivec2 lo = src_offset + ivec2(coord);
  ivec2 hi = min(lo + 1, src_offset + src_extent - 1);

  // For magnification, blend only where a pixel straddles a texel
  // boundary. Otherwise use bilinear weights at texel centers.
  vec2 weight = (fract(coord) - 0.5f) / min(scale, vec2(1.0f)) + 0.5f;
  weight = clamp(weight, vec2(0.0f), vec2(1.0f));

  // Manually interpolate in the correct color space
  o_color = mix(mix(input_to_sc_rgb(texelFetch(s_image, lo, 0)),
                    input_to_sc_rgb(texelFetch(s_image, ivec2(hi.x, lo.y), 0)), weight.x),
                mix(input_to_sc_rgb(texelFetch(s_image, ivec2(lo.x, hi.y), 0)),
                    input_to_sc_rgb(texelFetch(s_image, hi, 0)), weight.x),
                weight.y);

  o_color = composite_image(o_color);
  o_color = sc_rgb_to_output(o_color);
}
