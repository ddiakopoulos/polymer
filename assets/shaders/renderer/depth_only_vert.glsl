#version 450

// Depth-only caster stage with plain uniforms (no renderer UBO). The renderer core draws every caster once per shadow
// layer, with that layer's light view and projection; two products rather than one view-projection matrix, the
// arithmetic of the cascade geometry shader this stage replaced.

layout(location = 0) in vec3 inPosition;

uniform mat4 u_model;
uniform mat4 u_view;
uniform mat4 u_projection;

void main()
{
    gl_Position = u_projection * (u_view * (u_model * vec4(inPosition, 1.0)));
}
