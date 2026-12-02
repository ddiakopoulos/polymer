#version 450

// gl_heightfield_lighting (polymer-gfx-gl/gl-heightfield-lighting.hpp), pass 2 of 2. Moved verbatim from plotter-2024
// sand_dunes (terrain_occlusion.glsl, original code); its 3D view is the first client. Shaders read the field through
// lib/heightfield.glsl.
//
// The light field of the 3D view, one texel per cell of the light grid:
//
//   R, G  how far the surface lies under the shadow of the sun's upper and lower limb (meters,
//         positive = hidden): hf_shadow_comp.glsl's heights minus the surface. Kept as clearances
//         and not as a 0..1 shadow so the lighting pass can interpolate them between texels and
//         find the shadow's edge where the interpolated clearance crosses zero, which keeps the
//         edge sharp however far the view magnifies a texel.
//   B     sky visibility: the cosine-weighted share of the hemisphere about the surface normal
//         that clears the terrain's horizon, from horizon angles marched along 8 azimuths and
//         integrated per slice as in Jimenez et al. 2016 (GTAO), with the zenith as the view
//         vector. A slope counts as its own horizon and the far ground as a level one, so a free
//         face tilted by a sees (1 + cos a) / 2.
//   A     direct sun arriving: visible share of the disc times n.l. Averaged over a neighborhood
//         (the mips) it is the light the surrounding sand throws back into shadows.

layout(local_size_x = 32, local_size_y = 32) in;

layout(binding = 0, rgba16f) uniform writeonly image2D u_out;

uniform sampler2D u_relief_map;   // reconstructed heights, meters
uniform sampler2D u_reach;        // shadow heights of the upper and lower limb
uniform int u_size;
uniform float u_relief_lod;       // the relief mip with this grid's texels
uniform float u_cell;             // meters per texel of this grid
uniform float u_extent;           // meters across the domain
uniform vec4 u_sun_dir;           // xyz: toward the sun

const float pi = 3.14159265;
const int slice_count = 4;
const int step_count = 10;
const float horizon_reach = 120.0;   // meters

// Tangent of the terrain's horizon above level, looking along `dir` from (uv, h0). Steps grow
// geometrically and each reads the mip of about a third of its distance.
float horizon_tangent(vec2 uv, float h0, vec2 dir, float ratio)
{
    float tangent = 0.0;   // the ground runs on to a level horizon
    float d = u_cell;
    for (int i = 0; i < step_count; ++i)
    {
        float lod = u_relief_lod + log2(max(0.35 * d / u_cell, 1.0));
        tangent = max(tangent, (textureLod(u_relief_map, uv + dir * (d / u_extent), lod).r - h0) / d);
        d *= ratio;
    }
    return tangent;
}

// Cosine-weighted visible arc of one side of a slice: the horizon is at angle h from the zenith,
// the normal's projection into the slice at angle gamma
float visible_arc(float h, float gamma)
{
    return 0.25 * (-cos(2.0 * h - gamma) + cos(gamma) + 2.0 * h * sin(gamma));
}

void main()
{
    ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    if (p.x >= u_size || p.y >= u_size) return;
    vec2 uv = (vec2(p) + 0.5) / float(u_size);
    vec2 texel = vec2(1.0 / float(u_size), 0.0);

    float h = textureLod(u_relief_map, uv, u_relief_lod).r;
    vec2 slope = vec2(textureLod(u_relief_map, uv + texel.xy, u_relief_lod).r - textureLod(u_relief_map, uv - texel.xy, u_relief_lod).r,
                      textureLod(u_relief_map, uv + texel.yx, u_relief_lod).r - textureLod(u_relief_map, uv - texel.yx, u_relief_lod).r) / (2.0 * u_cell);
    vec3 n = normalize(vec3(-slope.x, 1.0, -slope.y));

    vec2 clearance = texelFetch(u_reach, p, 0).rg - h;
    float share = clamp(-clearance.x / max(clearance.y - clearance.x, 1e-4), 0.0, 1.0);
    share = share * share * (3.0 - 2.0 * share);

    float ratio = pow(horizon_reach / u_cell, 1.0 / float(step_count - 1));
    float sky = 0.0;
    for (int k = 0; k < slice_count; ++k)
    {
        float phi = (float(k) + 0.5) * pi / float(slice_count);
        vec2 dir = vec2(cos(phi), sin(phi));
        vec2 projected = vec2(dot(n.xz, dir), n.y);   // the normal within the slice: (along dir, up)
        float len = length(projected);
        float gamma = atan(projected.x, projected.y);
        float ahead = 0.5 * pi - atan(horizon_tangent(uv, h, dir, ratio));
        float behind = -(0.5 * pi - atan(horizon_tangent(uv, h, -dir, ratio)));
        ahead = gamma + min(ahead - gamma, 0.5 * pi);      // no further than the surface's own plane
        behind = gamma + max(behind - gamma, -0.5 * pi);
        sky += len * (visible_arc(ahead, gamma) + visible_arc(behind, gamma));
    }
    sky /= float(slice_count);

    imageStore(u_out, p, vec4(clearance, clamp(sky, 0.0, 1.0), share * max(dot(n, u_sun_dir.xyz), 0.0)));
}
