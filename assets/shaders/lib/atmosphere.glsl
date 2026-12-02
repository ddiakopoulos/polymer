// A physical sky over a spherical planet, seen from near its ground: air (Rayleigh), dust (Mie) and ozone, with the
// coefficients and layer profiles of Bruneton & Neyret 2008 as used by Hillaire 2020; dust takes the haze and absorbs
// toward the blue, as desert dust does. Moved verbatim from plotter-2024 sand_dunes (terrain_sky.glsl, original code;
// erfc_scaled is a clean-room fit, plotter-2024 src/sand_dunes/analysis/fit_erfc_scaled.py); its 3D view is the first
// client. Include-only: no #version, no uniforms and no uniform blocks.
//
// Every function reads the frame it shades in from an atmosphere_frame, which gl_physical_atmosphere
// (polymer-gfx-gl/gl-physical-atmosphere.hpp) computes in one dispatch (shaders/atmosphere/atmosphere_frame_comp.glsl)
// into a std140 buffer. A client declares
//     layout(std140, binding = B) uniform atmosphere_block { atmosphere_frame u_atmosphere; };
// binds the buffer there with gl_physical_atmosphere::bind_frame(B) and passes u_atmosphere:
//
//   sun_transmittance   sunlight reaching a point, in closed form: Chapman's grazing-incidence
//                       function for the two exponential layers, a four-sample column for ozone
//   multiple_scattering light scattered more than once, after Hillaire 2020: second-order
//                       scattering gathered over the sphere of directions, times the geometric
//                       series of the share that scatters again. The dispatch evaluates it at
//                       five altitudes (frame.multiple); multiple_at carries those to every lookup.
//   sky_radiance        the view ray marched to the top of the atmosphere
//   through_air         the same source function along a level path at the ground, in closed
//                       form, so far terrain converges on the sky's own horizon
//   sky_irradiance      the sky's irradiance on a free surface of normal n (L1 spherical harmonics)
//
// Frame: y up, meters, the planet's surface at y = 0. Radiance and irradiance are per unit sun irradiance above the
// atmosphere (ATMOSPHERE_SUN_IRRADIANCE); frame.exposure sets the scale.

// std140, written by atmosphere_frame_comp.glsl
struct atmosphere_frame
{
    vec3 sun_dir;           // toward the sun, unit
    float haze;             // 0..1: dust near the ground
    vec3 sun_ground;        // the sun's irradiance on a surface facing it, at the eye's altitude
    float eye_height;       // meters (the eye's y); the sky is seen from max(eye_height, 1)
    vec3 sky_flat;          // the sky's irradiance on a free surface of normal n: sky_flat + sky_tilt * n
    float exposure;         // 0.30 over the luminance of level ground of albedo 0.40 in the open, times exp2(exposure_ev)
    mat3 sky_tilt;
    vec3 multiple[5];       // multiple_scattering at ATMOSPHERE_MULTIPLE_ALTITUDES, per unit sun irradiance
    int loop_scale;         // always 1: a loop bound the compiler cannot fold, so it does not unroll the marches
};

const float ATMOSPHERE_PI = 3.14159265;
const float ATMOSPHERE_PLANET_RADIUS = 6360.0e3;
const float ATMOSPHERE_TOP = 6460.0e3;
const vec3 ATMOSPHERE_AIR_SCATTER = vec3(5.802e-6, 13.558e-6, 33.1e-6);    // per meter at sea level
const float ATMOSPHERE_AIR_SCALE = 8000.0;                                 // meters
const float ATMOSPHERE_DUST_SCALE = 1200.0;
const vec3 ATMOSPHERE_DUST_ALBEDO = vec3(0.98, 0.96, 0.91);                // desert dust absorbs a little, more toward the blue
const vec3 ATMOSPHERE_OZONE_ABSORB = vec3(0.650e-6, 1.881e-6, 0.085e-6);   // per meter at the layer's peak
const float ATMOSPHERE_OZONE_CENTER = 25.0e3;
const float ATMOSPHERE_OZONE_HALF_WIDTH = 15.0e3;
const vec3 ATMOSPHERE_SUN_IRRADIANCE = vec3(1.0);                          // above the atmosphere; exposure sets the scale
const float ATMOSPHERE_SUN_SOLID_ANGLE = 6.8e-5;
const vec3 ATMOSPHERE_GROUND_ALBEDO = vec3(0.40, 0.30, 0.19);              // the desert, for the light it returns to the sky

const float ATMOSPHERE_MULTIPLE_ALTITUDES[5] = float[5](0.0, 3.0e3, 9.0e3, 20.0e3, 45.0e3);

float dust_extinction(float haze) { return 2.0e-5 + 5.0e-4 * haze * haze; }   // per meter at the ground

struct atmosphere_medium
{
    vec3 scatter_air;
    vec3 scatter_dust;
    vec3 extinction;
};

atmosphere_medium medium_at(float h, float haze)
{
    float dust = dust_extinction(haze) * exp(-h / ATMOSPHERE_DUST_SCALE);
    atmosphere_medium m;
    m.scatter_air = ATMOSPHERE_AIR_SCATTER * exp(-h / ATMOSPHERE_AIR_SCALE);
    m.scatter_dust = ATMOSPHERE_DUST_ALBEDO * dust;
    m.extinction = m.scatter_air + vec3(dust) + ATMOSPHERE_OZONE_ABSORB * max(0.0, 1.0 - abs(h - ATMOSPHERE_OZONE_CENTER) / ATMOSPHERE_OZONE_HALF_WIDTH);
    return m;
}

float phase_air(float mu) { return 0.0596831 * (1.0 + mu * mu); }

// Dust as three Henyey-Greenstein lobes: the broad forward glow, the tight aureole coarse grains
// put around the sun, and a weak backward lobe, since real aerosols scatter more to the side and
// back than one lobe allows
float phase_lobe(float mu, float g) { return 0.0795775 * (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * mu, 1.5); }
float phase_dust(float mu) { return 0.74 * phase_lobe(mu, 0.78) + 0.11 * phase_lobe(mu, 0.955) + 0.15 * phase_lobe(mu, -0.25); }

// exp(z^2) erfc(z) for z >= 0 as t exp(P(t)), t = 1 / (1 + z/2). P: degree-9 minimax fit of ln(erfcx / t) over all
// z >= 0, coefficients rounded to float32 (plotter-2024 src/sand_dunes/analysis/fit_erfc_scaled.py): relative error 1.1e-7 for z in [0, 60]
float erfc_scaled(float z)
{
    float t = 1.0 / (1.0 + 0.5 * z);
    return t * exp(-1.26551223 + t * (1.0000242 + t * (0.374074727 + t * (0.0970074162 + t * (-0.187720761 + t * (0.283929557
                 + t * (-1.1454699 + t * (1.50038218 + t * (-0.82939899 + t * 0.172683895)))))))));
}

// Chapman's function: optical depth of an exponential layer along a ray leaving radius r at zenith
// cosine mu, in units of the layer's vertical depth above r. x = r / scale height.
float chapman(float x, float mu)
{
    if (mu >= 0.0) return sqrt(0.5 * ATMOSPHERE_PI * x) * erfc_scaled(sqrt(0.5 * x) * mu);
    // A ray that dips first: twice the level path at its lowest point, less the mirrored ray
    float x0 = x * sqrt(max(1.0 - mu * mu, 0.0));
    return 2.0 * sqrt(0.5 * ATMOSPHERE_PI * x0) * exp(min(x - x0, 60.0)) - sqrt(0.5 * ATMOSPHERE_PI * x) * erfc_scaled(-sqrt(0.5 * x) * mu);
}

// Ozone along the same ray: the layer's density integrated between the two shells that bound it
float ozone_column(float r, float mu)
{
    float inner = ATMOSPHERE_PLANET_RADIUS + ATMOSPHERE_OZONE_CENTER - ATMOSPHERE_OZONE_HALF_WIDTH;
    float outer = ATMOSPHERE_PLANET_RADIUS + ATMOSPHERE_OZONE_CENTER + ATMOSPHERE_OZONE_HALF_WIDTH;
    if (r >= outer) return 0.0;
    float perp = r * r * (1.0 - mu * mu);
    float t0 = (r < inner) ? -r * mu + sqrt(max(inner * inner - perp, 0.0)) : 0.0;
    float t1 = -r * mu + sqrt(max(outer * outer - perp, 0.0));
    float column = 0.0;
    for (int i = 0; i < 4; ++i)
    {
        float t = mix(t0, t1, (float(i) + 0.5) / 4.0);
        float h = sqrt(r * r + t * t + 2.0 * r * t * mu) - ATMOSPHERE_PLANET_RADIUS;
        column += max(0.0, 1.0 - abs(h - ATMOSPHERE_OZONE_CENTER) / ATMOSPHERE_OZONE_HALF_WIDTH);
    }
    return column * (t1 - t0) / 4.0;
}

// Share of the sun's light that reaches radius r, where the sun stands at zenith cosine mu
vec3 sun_transmittance(atmosphere_frame frame, float r, float mu)
{
    if (mu < 0.0 && r * r * (1.0 - mu * mu) < ATMOSPHERE_PLANET_RADIUS * ATMOSPHERE_PLANET_RADIUS) return vec3(0.0);   // behind the planet
    float h = r - ATMOSPHERE_PLANET_RADIUS;
    vec3 depth = ATMOSPHERE_AIR_SCATTER * (ATMOSPHERE_AIR_SCALE * exp(-h / ATMOSPHERE_AIR_SCALE) * chapman(r / ATMOSPHERE_AIR_SCALE, mu))
               + vec3(dust_extinction(frame.haze) * ATMOSPHERE_DUST_SCALE * exp(-h / ATMOSPHERE_DUST_SCALE) * chapman(r / ATMOSPHERE_DUST_SCALE, mu))
               + ATMOSPHERE_OZONE_ABSORB * ozone_column(r, mu);
    return exp(-depth);
}

vec3 multiple_at(atmosphere_frame frame, float h)
{
    for (int i = 1; i < 5; ++i)
    {
        if (h < ATMOSPHERE_MULTIPLE_ALTITUDES[i]) return mix(frame.multiple[i - 1], frame.multiple[i], (h - ATMOSPHERE_MULTIPLE_ALTITUDES[i - 1]) / (ATMOSPHERE_MULTIPLE_ALTITUDES[i] - ATMOSPHERE_MULTIPLE_ALTITUDES[i - 1]));
    }
    return frame.multiple[4];
}

// Integral of exp(-extinction * t) over a segment of length dt
vec3 segment_integral(vec3 extinction, float dt)
{
    vec3 x = extinction * dt;
    return mix(dt * (1.0 - 0.5 * x), (1.0 - exp(-x)) / max(extinction, vec3(1e-20)), step(vec3(1e-4), x));
}

// Light scattered more than once into any direction at altitude h, per unit sun irradiance. Reads the frame's sun,
// haze and loop scale only.
vec3 multiple_scattering(atmosphere_frame frame, float h)
{
    float r0 = ATMOSPHERE_PLANET_RADIUS + h;
    vec3 sun_local = vec3(sqrt(max(1.0 - frame.sun_dir.y * frame.sun_dir.y, 0.0)), frame.sun_dir.y, 0.0);
    vec3 second = vec3(0.0);
    vec3 again = vec3(0.0);
    for (int i = 0; i < 8 * frame.loop_scale; ++i)
    {
        float cz = 1.0 - 2.0 * (float(i) + 0.5) / 8.0;
        float sz = sqrt(1.0 - cz * cz);
        for (int j = 0; j < 8 * frame.loop_scale; ++j)
        {
            float azimuth = 2.0 * ATMOSPHERE_PI * (float(j) + 0.5) / 8.0;
            vec3 d = vec3(sz * cos(azimuth), cz, sz * sin(azimuth));
            float toward_sun = dot(d, sun_local);
            float ground_disc = r0 * r0 * (cz * cz - 1.0) + ATMOSPHERE_PLANET_RADIUS * ATMOSPHERE_PLANET_RADIUS;
            bool ground = cz < 0.0 && ground_disc >= 0.0;
            float reach = ground ? -r0 * cz - sqrt(ground_disc) : -r0 * cz + sqrt(max(r0 * r0 * (cz * cz - 1.0) + ATMOSPHERE_TOP * ATMOSPHERE_TOP, 0.0));
            vec3 through = vec3(1.0);
            for (int s = 0; s < 16 * frame.loop_scale; ++s)
            {
                float a = float(s) / 16.0;
                float b = float(s + 1) / 16.0;
                float t = reach * 0.5 * (a * a + b * b);
                float dt = reach * (b * b - a * a);
                float r = sqrt(r0 * r0 + t * t + 2.0 * r0 * t * cz);
                atmosphere_medium m = medium_at(max(h + (t * t + 2.0 * r0 * t * cz) / (r + r0), 0.0), frame.haze);
                vec3 scatter = m.scatter_air + m.scatter_dust;
                vec3 integral = segment_integral(m.extinction, dt);
                second += through * scatter * integral * sun_transmittance(frame, r, (r0 * sun_local.y + t * toward_sun) / r) / (4.0 * ATMOSPHERE_PI);
                again += through * scatter * integral;
                through *= exp(-m.extinction * dt);
            }
            if (ground)
            {
                float mu = (r0 * sun_local.y + reach * toward_sun) / ATMOSPHERE_PLANET_RADIUS;
                second += through * sun_transmittance(frame, ATMOSPHERE_PLANET_RADIUS, mu) * max(mu, 0.0) * ATMOSPHERE_GROUND_ALBEDO / ATMOSPHERE_PI;
            }
        }
    }
    return (second / 64.0) / (vec3(1.0) - again / 64.0);
}

// Radiance of the sky from the eye along d (d.y >= 0)
vec3 sky_radiance(atmosphere_frame frame, vec3 d, int steps)
{
    float mu = max(d.y, 0.0);
    float h0 = max(frame.eye_height, 1.0);
    float r0 = ATMOSPHERE_PLANET_RADIUS + h0;
    float reach = -r0 * mu + sqrt(max(r0 * r0 * (mu * mu - 1.0) + ATMOSPHERE_TOP * ATMOSPHERE_TOP, 0.0));
    float toward_sun = dot(d, frame.sun_dir);
    float to_air = phase_air(toward_sun);
    float to_dust = phase_dust(toward_sun);
    vec3 radiance = vec3(0.0);
    vec3 through = vec3(1.0);
    for (int i = 0; i < steps * frame.loop_scale; ++i)
    {
        // Segments lengthen quadratically: the dense air is at the start of the ray
        float a = float(i) / float(steps);
        float b = float(i + 1) / float(steps);
        float t = reach * 0.5 * (a * a + b * b);
        float dt = reach * (b * b - a * a);
        float r = sqrt(r0 * r0 + t * t + 2.0 * r0 * t * mu);
        float h = h0 + (t * t + 2.0 * r0 * t * mu) / (r + r0);
        atmosphere_medium m = medium_at(h, frame.haze);
        vec3 source = sun_transmittance(frame, r, (r0 * frame.sun_dir.y + t * toward_sun) / r) * (m.scatter_air * to_air + m.scatter_dust * to_dust)
                    + (m.scatter_air + m.scatter_dust) * multiple_at(frame, h);
        radiance += through * source * segment_integral(m.extinction, dt);
        through *= exp(-m.extinction * dt);
    }
    return radiance * ATMOSPHERE_SUN_IRRADIANCE;
}

// A surface radiance seen through `dist` meters of ground-level air along `ray`
vec3 through_air(atmosphere_frame frame, vec3 radiance, vec3 ray, float dist)
{
    atmosphere_medium m = medium_at(max(frame.eye_height, 1.0), frame.haze);
    float toward_sun = dot(ray, frame.sun_dir);
    vec3 source = frame.sun_ground * (m.scatter_air * phase_air(toward_sun) + m.scatter_dust * phase_dust(toward_sun))
                + (m.scatter_air + m.scatter_dust) * frame.multiple[0] * ATMOSPHERE_SUN_IRRADIANCE;
    vec3 through = exp(-m.extinction * dist);
    return radiance * through + source / m.extinction * (1.0 - through);
}

// The sky's irradiance on a free surface of normal n (y up)
vec3 sky_irradiance(atmosphere_frame frame, vec3 n) { return frame.sky_flat + frame.sky_tilt * n; }
