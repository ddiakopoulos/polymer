#version 450

// gl_physical_atmosphere's precompute (polymer-gfx-gl/gl-physical-atmosphere.hpp): one work group writes the frame that
// lib/atmosphere.glsl shades with. Moved from plotter-2024 sand_dunes (terrain_light_vert.glsl, original code), where
// every vertex of the lighting pass's full-screen quad ran it, every frame. Each value is evaluated as the vertex stage
// evaluated it, and each sum runs in its order: invocations 0-4 evaluate multiple scattering at one altitude each, all
// 32 march the sky along one direction of the irradiance projection each, and invocation 0 sums and writes.

layout(local_size_x = 32) in;

#include "lib/atmosphere.glsl"

layout(std140, binding = 0) writeonly buffer atmosphere_frame_out
{
    atmosphere_frame result;
};

uniform vec3 u_sun_dir;             // toward the sun, unit
uniform float u_haze;               // 0..1
uniform float u_eye_height;         // meters
uniform float u_exposure_ev;        // on top of the analytic exposure
uniform int u_loop_scale = 1;       // always 1: a loop bound the compiler cannot fold, so it does not unroll the marches

shared vec3 s_multiple[5];
shared vec3 s_direction[32];
shared vec3 s_radiance[32];

void main()
{
    uint index = gl_LocalInvocationIndex;

    atmosphere_frame frame;
    frame.sun_dir = u_sun_dir;
    frame.haze = u_haze;
    frame.eye_height = u_eye_height;
    frame.loop_scale = u_loop_scale;

    if (index < 5u) s_multiple[index] = multiple_scattering(frame, ATMOSPHERE_MULTIPLE_ALTITUDES[index]);
    memoryBarrierShared();
    barrier();
    for (int i = 0; i < 5; ++i) frame.multiple[i] = s_multiple[i];

    // The sky's radiance projected onto the first two bands of spherical harmonics and convolved
    // with the cosine lobe (Ramamoorthi & Hanrahan 2001), sampled evenly in solid angle over the
    // upper hemisphere: 4 heights x 8 azimuths. A uniform sky of radiance 1 gives (pi / 2)(1 + n.y).
    int i = int(index) / 8;
    int j = int(index) % 8;
    float y = (float(i) + 0.5) / 4.0;
    float s = sqrt(1.0 - y * y);
    float azimuth = 2.0 * ATMOSPHERE_PI * (float(j) + 0.5) / 8.0;
    vec3 d = vec3(s * cos(azimuth), y, s * sin(azimuth));
    s_direction[index] = d;
    s_radiance[index] = sky_radiance(frame, d, 10);
    memoryBarrierShared();
    barrier();
    if (index != 0u) return;

    frame.sun_ground = ATMOSPHERE_SUN_IRRADIANCE * sun_transmittance(frame, ATMOSPHERE_PLANET_RADIUS + max(frame.eye_height, 1.0), frame.sun_dir.y);

    vec3 sum = vec3(0.0);
    mat3 moment = mat3(0.0);
    for (int k = 0; k < 32 * u_loop_scale; ++k)
    {
        sum += s_radiance[k];
        moment += outerProduct(s_radiance[k], s_direction[k]);
    }
    float solid_angle = 2.0 * ATMOSPHERE_PI / 32.0;
    frame.sky_flat = 0.25 * solid_angle * sum;
    frame.sky_tilt = 0.5 * solid_angle * moment;

    // Exposed for level ground in the open: the scene keeps its brightness as the sun moves
    vec3 level = frame.sun_ground * max(frame.sun_dir.y, 0.0) + frame.sky_flat + frame.sky_tilt * vec3(0.0, 1.0, 0.0);
    frame.exposure = 0.30 * exp2(u_exposure_ev) / (dot(level, vec3(0.2126, 0.7152, 0.0722)) * 0.40 / ATMOSPHERE_PI);

    result = frame;
}
