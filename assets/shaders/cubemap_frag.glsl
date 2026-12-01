#version 450

#include "renderer_bindings.glsl"

out vec4 f_color;

in vec3 position;

void main()
{
    f_color = textureLod(sc_radiance, position, 0);
}