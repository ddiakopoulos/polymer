#version 450

#include "renderer_bindings.glsl"

layout (location = 0) in vec3 in_position;

out vec3 direction;

void main()
{
    direction = normalize(in_position);
    vec4 worldPosition = u_modelMatrix * vec4(in_position, 1);
	gl_Position = u_viewProjMatrix * worldPosition;
}