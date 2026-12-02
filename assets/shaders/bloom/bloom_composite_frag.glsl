#version 450
// Bloom composite adapted from three.js UnrealBloomPass (MIT, Copyright © 2010-2026 three.js authors). See COPYING.
// An HDR pass: input + strength * bloom stays linear; post_chain's output transform tonemaps.

uniform sampler2D s_hdr_color;
uniform sampler2D s_bloom_0;
uniform sampler2D s_bloom_1;
uniform sampler2D s_bloom_2;
uniform sampler2D s_bloom_3;
uniform sampler2D s_bloom_4;
uniform float u_bloom_strength;
uniform float u_bloom_radius;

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

    f_color = vec4(hdr_color + bloom * u_bloom_strength, 1.0);
}
