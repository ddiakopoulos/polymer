#version 450
// Bloom composite adapted from three.js UnrealBloomPass (MIT, Copyright © 2010-2026 three.js authors).
// The tone curves are lib/tonemap.glsl's. See COPYING.

#include "lib/tonemap.glsl"

uniform sampler2D s_hdr_color;
uniform sampler2D s_bloom_0;
uniform sampler2D s_bloom_1;
uniform sampler2D s_bloom_2;
uniform sampler2D s_bloom_3;
uniform sampler2D s_bloom_4;
uniform float u_bloom_strength;
uniform float u_bloom_radius;
uniform float u_exposure;
uniform float u_gamma;
uniform int u_tonemap_mode;

in vec2 v_texcoord;
out vec4 f_color;

float lerp_bloom_factor(float factor)
{
    return mix(factor, 1.2 - factor, u_bloom_radius);
}

void main()
{
    vec3 hdr_color = texture(s_hdr_color, v_texcoord).rgb;

    vec3 bloom = vec3(0.0);
    bloom += lerp_bloom_factor(1.0) * texture(s_bloom_0, v_texcoord).rgb;
    bloom += lerp_bloom_factor(0.8) * texture(s_bloom_1, v_texcoord).rgb;
    bloom += lerp_bloom_factor(0.6) * texture(s_bloom_2, v_texcoord).rgb;
    bloom += lerp_bloom_factor(0.4) * texture(s_bloom_3, v_texcoord).rgb;
    bloom += lerp_bloom_factor(0.2) * texture(s_bloom_4, v_texcoord).rgb;

    vec3 color = hdr_color + bloom * u_bloom_strength;

    // gl_unreal_bloom's modes 0-4: none, Filmic, Hejl, ACES (Hill fit), ACES (Narkowicz fit)
    int op = u_tonemap_mode == 4 ? TONEMAP_ACES_NARKOWICZ : (u_tonemap_mode == 3 ? TONEMAP_ACES_HILL : (u_tonemap_mode == 2 ? TONEMAP_HEJL : (u_tonemap_mode == 1 ? TONEMAP_FILMIC : TONEMAP_LINEAR)));
    color = tonemap(color * u_exposure, op, vec2(1.0));

    color = pow(color, vec3(1.0 / u_gamma));

    f_color = vec4(color, 1.0);
}
