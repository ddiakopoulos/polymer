// DEAD CODE (cleanup required): no program registers this file since PC4 S11; PC9 deletes it.
#include "renderer_common.glsl"

layout(location = 0) in vec2 inVertexAttr;

void main(void)
{	
	gl_Position = vec4(inVertexAttr, 0.0, 1.0);
}