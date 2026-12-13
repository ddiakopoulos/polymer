#version 450

// post_chain's output transform (gl-post-chain.hpp), drawn with fullscreen_vert.glsl into the RGBA8 display target at
// render size: exposure, the operator, the exact sRGB OETF, then the optional PCG dither. Passthrough skips the curve
// and the OETF.

#include "lib/tonemap.glsl"

uniform sampler2D s_hdr;
uniform int u_operator;         // TONEMAP_*, the order of the C++ enum class tonemap_operator
uniform float u_exposure;       // exp2(exposure_ev)
uniform vec2 u_agx_grade;
uniform int u_dither;
uniform int u_skip_srgb;

out vec4 f_color;

void main()
{
    vec3 color = texelFetch(s_hdr, ivec2(gl_FragCoord.xy), 0).rgb * u_exposure;
    if (u_operator != TONEMAP_PASSTHROUGH)
    {
        color = max(tonemap(color, u_operator, u_agx_grade), vec3(0.0));
        if (u_skip_srgb == 0) color = linear_to_srgb(color);
    }
    if (u_dither != 0) color = dither_8bit(color, gl_FragCoord.xy);
    f_color = vec4(color, 1.0);
}
