// sRGB transfer functions, exact (IEC 61966-2-1: the piecewise curve with the 2.4 exponent, not a 2.2 gamma). Colour
// maps (albedo, emissive, diffuse) upload as stored (UNORM) and decode here, once. Include-only: no #version.

vec3 srgb_to_linear(vec3 c)
{
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

vec3 linear_to_srgb(vec3 c)
{
    return mix(12.92 * c, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
}
