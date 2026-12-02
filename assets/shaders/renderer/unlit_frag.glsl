// The unlit material's fragment stage: vertex colour x item colour. Without vertex_color the item colour passes exactly;
// a colour through the varying may differ from the vertex value by about 2^-11 (interpolation precision).

#include "renderer_common.glsl"

in vec4 v_color;

uniform int u_vertex_color;

out vec4 f_color;

void main()
{
    vec4 vertex_color = u_vertex_color != 0 ? v_color : vec4(1.0);
    f_color = vertex_color * u_objectColor;
}
