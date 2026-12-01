// The output transform's curves: one operator list for Polymer's tone mapping. tonemap_agx, linear_to_srgb and
// dither_8bit are plotter-2024 sand_dunes' display code (sand calls tonemap_agx with its grade, vec2(1.22, 1.25)).
//
// AgX: Troy Sobotka's, in Benjamin Wrensch's minimal form as three.js carries it (MIT, Copyright 2010-2026 three.js
// authors), with Filament's inset and outset matrices (Apache-2.0); the grade (a power on the encoded value,
// saturation about its luma) is sand_dunes'. aces_hill: Stephen Hill's fit (BakingLab ACES.hlsl, MIT, Copyright (c)
// 2016 MJP) with three.js' 1/0.6 exposure scale. See COPYING. Include-only: no #version; compiles under 330 and 450.
// Every operator takes color already multiplied by the exposure.

#include "lib/hash.glsl"

// Linear sRGB in, linear sRGB out, over a 16.5-stop range around middle grey
vec3 tonemap_agx(vec3 color, vec2 grade)   // grade = (power, saturation); sand_dunes: (1.22, 1.25)
{
    const mat3 srgb_to_rec2020 = mat3(vec3(0.6274, 0.0691, 0.0164), vec3(0.3293, 0.9195, 0.0880), vec3(0.0433, 0.0113, 0.8956));
    const mat3 rec2020_to_srgb = mat3(vec3(1.6605, -0.1246, -0.0182), vec3(-0.5876, 1.1329, -0.1006), vec3(-0.0728, -0.0083, 1.1187));
    const mat3 inset = mat3(vec3(0.856627153315983, 0.137318972929847, 0.11189821299995),
                            vec3(0.0951212405381588, 0.761241990602591, 0.0767994186031903),
                            vec3(0.0482516061458583, 0.101439036467562, 0.811302368396859));
    const mat3 outset = mat3(vec3(1.1271005818144368, -0.1413297634984383, -0.14132976349843826),
                             vec3(-0.11060664309660323, 1.157823702216272, -0.11060664309660294),
                             vec3(-0.016493938717834573, -0.016493938717834257, 1.2519364065950405));
    const float min_ev = -12.47393;
    const float max_ev = 4.026069;

    color = inset * (srgb_to_rec2020 * color);
    color = clamp((log2(max(color, vec3(1e-10))) - min_ev) / (max_ev - min_ev), 0.0, 1.0);
    vec3 x2 = color * color;
    vec3 x4 = x2 * x2;
    color = 15.5 * x4 * x2 - 40.14 * x4 * color + 31.96 * x4 - 6.868 * x2 * color + 0.4298 * x2 + 0.1191 * color - 0.00232;

    // The base curve is flat by design, a starting point for a grade. This one adds the contrast
    // and color of a print: a power on the encoded value and saturation about its luma.
    color = pow(max(color, vec3(0.0)), vec3(grade.x));
    float luma = dot(color, vec3(0.2126, 0.7152, 0.0722));
    color = luma + grade.y * (color - luma);

    color = outset * color;
    color = pow(max(color, vec3(0.0)), vec3(2.2));
    return clamp(rec2020_to_srgb * color, 0.0, 1.0);
}

vec3 linear_to_srgb(vec3 c)
{
    return mix(12.92 * c, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
}

// +-0.5/255 of the pixel's hash on every channel, after the OETF: breaks 8-bit banding; static per pixel
vec3 dither_8bit(vec3 color, vec2 frag_coord)
{
    uvec2 pixel = uvec2(frag_coord);
    color += (float(pcg_hash(pixel.x + pcg_hash(pixel.y))) * (1.0 / 4294967296.0) - 0.5) / 255.0;
    return color;
}

// Reinhard on luminance
vec3 tonemap_reinhard(vec3 color)
{
    float luminance = dot(color, vec3(0.2126, 0.7152, 0.0722));
    float mapped_luminance = luminance / (1.0 + luminance);
    return (mapped_luminance / max(luminance, 0.0001)) * color;
}

// ACES 1.x RRT + ODT, Krzysztof Narkowicz's fit (2016)
vec3 tonemap_aces_narkowicz(vec3 x)
{
    float a = 2.51;
    float b = 0.03;
    float c = 2.43;
    float d = 0.59;
    float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

// ACES 1.x RRT + sRGB ODT, Stephen Hill's fit (not ACES 2.0)
const mat3 ACES_INPUT_MAT = mat3(
    0.59719, 0.35458, 0.04823,
    0.07600, 0.90834, 0.01566,
    0.02840, 0.13383, 0.83777
);

const mat3 ACES_OUTPUT_MAT = mat3(
     1.60475, -0.53108, -0.07367,
    -0.10208,  1.10813, -0.00605,
    -0.00327, -0.07276,  1.07602
);

vec3 rrt_and_odt_fit(vec3 v)
{
    vec3 a = v * (v + 0.0245786) - 0.000090537;
    vec3 b = v * (0.983729 * v + 0.4329510) + 0.238081;
    return a / b;
}

vec3 tonemap_aces_hill(vec3 color)
{
    color *= 1.0 / 0.6;   // 1/0.6 brightening from three.js ACESFilmicToneMapping
    color = color * ACES_INPUT_MAT;
    color = rrt_and_odt_fit(color);
    color = color * ACES_OUTPUT_MAT;
    return clamp(color, 0.0, 1.0);
}

// Uncharted 2 / Filmic (John Hable), white point 11.2
vec3 filmic_curve(vec3 x)
{
    const float A = 0.15, B = 0.50, C = 0.10, D = 0.20, E = 0.02, F = 0.30;
    return ((x * (A * x + C * B) + D * E) / (x * (A * x + B) + D * F)) - E / F;
}

vec3 tonemap_filmic(vec3 color)
{
    color = filmic_curve(color);
    vec3 white_scale = 1.0 / filmic_curve(vec3(11.2));
    return color * white_scale;
}

// Named "Hejl" in Polymer's UIs, but a Hable-form curve with a 0.004 toe offset and scale 1.25,
// not the Hejl-Burgess-Dawson curve x(6.2x + 0.5) / (x(6.2x + 1.7) + 0.06)
vec3 tonemap_hejl(vec3 color)
{
    const float A = 0.22, B = 0.3, C = 0.1, D = 0.2, E = 0.01, F = 0.3;
    const float Scl = 1.25;
    vec3 h = max(vec3(0.0), color - vec3(0.004));
    return (h * ((Scl * A) * h + Scl * vec3(C * B)) + Scl * vec3(D * E)) /
           (h * (A * h + vec3(B)) + vec3(D * F)) - Scl * vec3(E / F);
}

// The operator list; the order of PC7's C++ enum class tonemap_operator: keep the two in step
const int TONEMAP_PASSTHROUGH = 0;
const int TONEMAP_LINEAR = 1;
const int TONEMAP_REINHARD = 2;
const int TONEMAP_ACES_NARKOWICZ = 3;
const int TONEMAP_ACES_HILL = 4;
const int TONEMAP_FILMIC = 5;
const int TONEMAP_HEJL = 6;
const int TONEMAP_AGX = 7;

// Passthrough and linear return the input
vec3 tonemap(vec3 exposed, int op, vec2 agx_grade)
{
    if (op == TONEMAP_REINHARD) return tonemap_reinhard(exposed);
    if (op == TONEMAP_ACES_NARKOWICZ) return tonemap_aces_narkowicz(exposed);
    if (op == TONEMAP_ACES_HILL) return tonemap_aces_hill(exposed);
    if (op == TONEMAP_FILMIC) return tonemap_filmic(exposed);
    if (op == TONEMAP_HEJL) return tonemap_hejl(exposed);
    if (op == TONEMAP_AGX) return tonemap_agx(exposed, agx_grade);
    return exposed;
}
