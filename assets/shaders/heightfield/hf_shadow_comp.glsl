#version 450

// gl_heightfield_lighting (polymer-gfx-gl/gl-heightfield-lighting.hpp), pass 1 of 2. Moved verbatim from plotter-2024
// sand_dunes (terrain_shadow.glsl, original code); its 3D view is the first client.
//
// Shadow heights of the sun over the reconstructed surface, one for each limb of its disc:
//
//   S(x) = max over j >= 1 of  h(x + j d) - j * drop
//
// with d one grid step toward the sun and drop the height a ray toward that limb gains over the
// step. A point at x has the limb hidden by terrain exactly when it lies below S(x). The upper
// limb's S bounds the umbra and the lower limb's the penumbra, so the share of the disc a point
// sees follows from where its height falls between the two: a penumbra as wide as the sun's
// half-degree makes it, a few centimeters behind a crest and meters at the far end of a long
// shadow (the horizon-map idea of Snyder & Nowrouzezahrai 2008, for one light).
//
// The maximum is built by doubling: pass 0 takes one step, and pass k joins the first 2^(k-1)
// steps to the next 2^(k-1), read from the same field 2^(k-1) steps on and lowered by as many
// drops. log2(reach) passes cover every occluder. Steps run one texel along the grid axis nearer
// the sun's azimuth, so only the other axis is interpolated.

layout(local_size_x = 32, local_size_y = 32) in;

layout(binding = 0, rg32f) uniform writeonly image2D u_out;   // R: upper limb, G: lower limb (meters)

uniform sampler2D u_relief_map;   // reconstructed heights (pass 0)
uniform sampler2D u_source;       // the previous pass's shadow heights
uniform int u_pass;
uniform int u_size;
uniform float u_relief_lod;       // the relief mip with this grid's texels
uniform vec2 u_step_uv;           // d
uniform vec2 u_drop;              // meters per step toward the upper and lower limb
uniform float u_span;             // steps the source covers: 2^(pass - 1)

void main()
{
    ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    if (p.x >= u_size || p.y >= u_size) return;
    vec2 uv = (vec2(p) + 0.5) / float(u_size);

    vec2 reach;
    if (u_pass == 0)
    {
        reach = vec2(textureLod(u_relief_map, uv + u_step_uv, u_relief_lod).r) - u_drop;
    }
    else
    {
        reach = max(texelFetch(u_source, p, 0).rg, textureLod(u_source, uv + u_span * u_step_uv, 0.0).rg - u_span * u_drop);
    }
    imageStore(u_out, p, vec4(reach, 0.0, 0.0));
}
