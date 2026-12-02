// Shading with gl_heightfield_lighting's light field (polymer-gfx-gl/gl-heightfield-lighting.hpp): RGBA16F with mips,
// R and G = how far the surface lies under the shadow heights of the sun's upper and lower limb (meters, positive =
// hidden), B = sky visibility, A = direct sun arriving. Moved verbatim from plotter-2024 sand_dunes' lighting pass
// (original code; hf_sample_cubic after Sigg & Hadwiger 2005); its 3D view is the first client. Include-only: no
// #version, no uniforms.
//
// A point at uv (the heightfield's texture space: x along u, z along v) whose pixel spans `footprint` meters:
//   light_cell = extent / the light field's size; light_lod = max(log2(footprint / light_cell), 0)
//   light      = hf_light_at(light_map, uv, light_lod)
//   around     = textureLod(light_map, uv, max(light_lod, log2(24.0 / light_cell)))   (sand: the light 24 m around)
//   direct     = sun_ground * hf_sun_share(light.rg, 0.5 * footprint * sun_dir.y) * n.l * brdf
//   indirect   = albedo / pi * hf_sky_and_bounce(...)

const float HF_PI = 3.14159265;

// Cubic B-spline through a map's level-0 texels from four bilinear taps (Sigg & Hadwiger 2005)
vec4 hf_sample_cubic(sampler2D map, vec2 uv)
{
    vec2 size = vec2(textureSize(map, 0));
    vec2 st = uv * size - 0.5;
    vec2 i = floor(st);
    vec2 f = st - i;
    vec2 f2 = f * f;
    vec2 f3 = f2 * f;
    vec2 w0 = (1.0 - 3.0 * f + 3.0 * f2 - f3) / 6.0;
    vec2 w1 = (4.0 - 6.0 * f2 + 3.0 * f3) / 6.0;
    vec2 w3 = f3 / 6.0;
    vec2 w2 = 1.0 - w0 - w1 - w3;
    vec2 s0 = w0 + w1;
    vec2 s1 = w2 + w3;
    vec2 t0 = (i - 0.5 + w1 / s0) / size;
    vec2 t1 = (i + 1.5 + w3 / s1) / size;
    return s0.y * (s0.x * textureLod(map, vec2(t0.x, t0.y), 0.0) + s1.x * textureLod(map, vec2(t1.x, t0.y), 0.0))
         + s1.y * (s0.x * textureLod(map, vec2(t0.x, t1.y), 0.0) + s1.x * textureLod(map, vec2(t1.x, t1.y), 0.0));
}

// The light field at the mip of a point's footprint. Magnified (light_lod < 1) it is the cubic B-spline through the
// texels, so the clearances interpolate smoothly and the shadow's edge, where they cross zero, stays sharp however far
// the view magnifies a texel.
vec4 hf_light_at(sampler2D light_map, vec2 uv, float light_lod)
{
    return (light_lod < 1.0) ? mix(hf_sample_cubic(light_map, uv), textureLod(light_map, uv, 1.0), light_lod) : textureLod(light_map, uv, light_lod);
}

// Share of the sun's disc seen from a point lying `clearance` under the shadows of its upper and
// lower limb. `soften` widens the edge to a pixel where the penumbra is narrower than one.
float hf_sun_share(vec2 clearance, float soften)
{
    float share = clamp((soften - clearance.x) / max(clearance.y - clearance.x + 2.0 * soften, 1e-4), 0.0, 1.0);
    return share * share * (3.0 - 2.0 * share);
}

// Sky light by the share of sky in view; the rest of the hemisphere is filled by the ground around, lit by the sun and
// sky it receives, bounce after bounce. Irradiance: the caller multiplies it by albedo / pi.
//   sky_on_plane    the sky's irradiance on the surface's plane with nothing in the way
//   sky_on_level    the same on level ground
//   sun_ground      the sun's irradiance on a surface facing it
//   n               the surface normal, y up
//   sky_seen        the sky visibility at the point (the light field's B)
//   around          the light field over the neighborhood the bounce comes from
//   ground_albedo   the albedo of the ground around
vec3 hf_sky_and_bounce(vec3 sky_on_plane, vec3 sky_on_level, vec3 sun_ground, vec3 n, float sky_seen, vec4 around, vec3 ground_albedo)
{
    vec3 sky = max(sky_on_plane, vec3(0.0)) * min(sky_seen / (0.5 + 0.5 * n.y), 1.0);
    vec3 thrown = ground_albedo / HF_PI * (sun_ground * around.a + sky_on_level * around.b) / (vec3(1.0) - ground_albedo * (1.0 - around.b));
    vec3 bounce = HF_PI * thrown * (1.0 - sky_seen);
    return sky + bounce;
}
