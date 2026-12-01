#version 450

#include "renderer_bindings.glsl"

layout(location = 0) in vec3 inPosition;
out vec3 position;

void main()
{
    gl_Position = u_projMatrix * mat4(mat3(u_viewMatrix)) * vec4(inPosition, 1.0);
   	position = inPosition;
}