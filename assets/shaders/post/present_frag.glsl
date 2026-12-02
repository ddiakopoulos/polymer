#version 450

// post_chain's present (gl-post-chain.hpp), drawn with fullscreen_vert.glsl into the caller's rect: texel for texel when
// the display texture matches the rect, bilinear when it is a multiple of it (supersampling).

uniform sampler2D s_display;
uniform vec2 u_origin;          // the rect's lower-left corner in the output framebuffer
uniform int u_filtered;

in vec2 v_texcoord;
out vec4 f_color;

void main()
{
    if (u_filtered != 0) f_color = texture(s_display, v_texcoord);
    else f_color = texelFetch(s_display, ivec2(gl_FragCoord.xy - u_origin), 0);
}
