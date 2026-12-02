// The unlit material's vertex stage (polymer-engine/renderer/unlit-material.hpp): position and vec4 colour only

#include "renderer_common.glsl"

layout(location = 0) in vec3 inPosition;
layout(location = 2) in vec4 inColor;

uniform float u_point_size;

out vec4 v_color;

void main()
{
    gl_Position = u_viewProjMatrix * (u_modelMatrix * vec4(inPosition, 1.0));
    gl_PointSize = u_point_size;
    v_color = inColor;
}
