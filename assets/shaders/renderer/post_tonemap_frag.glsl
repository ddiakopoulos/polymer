#version 330

#include "lib/tonemap.glsl"

uniform sampler2D s_texColor;
uniform float u_exposure = 1.0;
uniform float u_gamma = 2.2;
uniform int u_tonemapMode = 2;  // 0 = none, 1 = Reinhard, 2 = ACES (Narkowicz)

in vec2 v_texcoord0;

out vec4 f_color;

void main()
{
    vec3 color = texture(s_texColor, v_texcoord0).rgb * u_exposure;
    int op = u_tonemapMode == 2 ? TONEMAP_ACES_NARKOWICZ : (u_tonemapMode == 1 ? TONEMAP_REINHARD : TONEMAP_LINEAR);
    color = tonemap(color, op, vec2(1.0));
    f_color = vec4(pow(color, vec3(1.0 / u_gamma)), 1.0);
}
