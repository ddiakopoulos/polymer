// The output transform's curves, from plotter-2024 sand_dunes' display code (moved verbatim): AgX with sand's grade,
// the exact sRGB OETF, and an 8-bit dither.
//
// AgX: Troy Sobotka's, in Benjamin Wrensch's minimal form as three.js carries it (MIT, Copyright 2010-2026 three.js
// authors), with Filament's inset and outset matrices (Apache-2.0); the grade (a power on the encoded value,
// saturation about its luma) is sand_dunes'. See COPYING. Include-only: no #version; compiles under 330 and 450.

#include "lib/hash.glsl"

// Linear sRGB in, linear sRGB out, over a 16.5-stop range around middle grey
vec3 tonemap_agx(vec3 color)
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
    color = pow(max(color, vec3(0.0)), vec3(1.22));
    float luma = dot(color, vec3(0.2126, 0.7152, 0.0722));
    color = luma + 1.25 * (color - luma);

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
