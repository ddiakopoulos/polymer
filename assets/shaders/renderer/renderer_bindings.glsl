// The renderer core's frame bindings (renderer-core.hpp): uniform blocks 0-2 and the frame's texture units 16-22.
// The blocks are std140 and mirrored in C++ by renderer/frame-uniforms.hpp; the renderer gate checks every member's
// offset and each block's size against it, so change both together. No #version and no macros: the includer sets them.

const int MAX_DIRECTIONAL_LIGHTS = 4;
const int MAX_POINT_LIGHTS = 4;
const int NUM_CASCADES = 2;

struct DirectionalLight
{
    vec4 direction;                             // xyz towards the light
    vec4 color;                                 // w = intensity
};

struct PointLight
{
    vec4 position;                              // w = radius
    vec4 color;
};

layout(binding = 0, std140) uniform PerFrame
{
    DirectionalLight u_directionalLights[MAX_DIRECTIONAL_LIGHTS];
    PointLight u_pointLights[MAX_POINT_LIGHTS];
    vec4 u_hemisphereUp;
    vec4 u_hemisphereSky;
    vec4 u_hemisphereGround;
    mat4 u_cascadesMatrix[NUM_CASCADES];
    vec4 u_cascadesPlane[NUM_CASCADES];         // x = near, y = far split (view-space depth)
    int u_activeDirectionalLights;
    int u_activePointLights;
    int u_shadowLight;                          // the directional light with this frame's shadow map; -1 = none
    int u_shadowFilter;                         // 0 hard, 1 PCF 3x3 (lib/shadow.glsl)
    float u_shadowBias;                         // subtracted from the receiver's light-space depth
    float u_time;
    vec2 resolution;
    vec2 invResolution;
};

layout(binding = 1, std140) uniform PerView
{
    mat4 u_viewMatrix;
    mat4 u_projMatrix;
    mat4 u_viewProjMatrix;
    mat4 u_invViewProjMatrix;
    vec4 u_eyePos;
    float u_nearClip;
    float u_farClip;
};

layout(binding = 2, std140) uniform PerObject
{
    mat4 u_modelMatrix;
    mat4 u_modelMatrixIT;
    mat4 u_modelViewMatrix;
    vec4 u_objectColor;
    float u_receiveShadow;
};

layout(binding = 16) uniform sampler2DArrayShadow s_csmArray;    // compare sampler: LEQUAL, LINEAR, border 1
layout(binding = 17) uniform sampler2DArray s_shadowDepth;       // the same array, raw depth: NEAREST, CLAMP_TO_EDGE
layout(binding = 18) uniform samplerCube sc_irradiance;
layout(binding = 19) uniform samplerCube sc_radiance;
layout(binding = 20) uniform sampler2D s_dfg_lut;
layout(binding = 21) uniform sampler2D s_sceneColor;
layout(binding = 22) uniform sampler2D s_sceneDepth;
