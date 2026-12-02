// Microfacet BRDF terms of the metallic-roughness model: Schlick Fresnel, height-correlated Smith-GGX visibility, the GGX
// distribution, the clear coat's Kelemen visibility and an analytic env BRDF. Users: renderer/pbr_material_frag.glsl and
// renderer/bubble_material_frag.glsl. Include-only: no #version, no uniform blocks and no macros from the includer.
//
// NOTATION: N surface normal, V towards the eye, L towards the light, H = normalize(V + L); NdotL etc. are clamped dot
// products. alpha is the GGX roughness, the perceptual roughness squared (Burley 2012). f0 and f90 are the Fresnel
// reflectance at normal and grazing incidence.
//
// [1] Karis, "Real Shading in Unreal Engine 4" (SIGGRAPH 2013)
// [2] Burley, "Physically-Based Shading at Disney" (SIGGRAPH 2012)
// [3] Google Filament PBR documentation, https://google.github.io/filament/Filament.html

const float BRDF_PI = 3.1415926535897932384626433832795;

////////////////////////////////////////////////////////////////////////////////
// FRESNEL REFLECTANCE (F term of Cook-Torrance BRDF)
////////////////////////////////////////////////////////////////////////////////
//
// The ratio of reflected light depends on the angle of incidence: f0 at normal incidence, approaching f90 (1 for most
// materials) at grazing angles. Schlick's approximation of the Fresnel equations:
//
//   F_Schlick(θ) = f0 + (f90 - f0) * (1 - cos(θ))^5
//
// Evaluated with VdotH (the angle of incidence onto the microfacet whose normal is H), not NdotV. At normal incidence the
// exact equations reduce to f0 = ((n1 - n2) / (n1 + n2))², so an air-material interface has f0 = ((n - 1) / (n + 1))².
// The clamp keeps 1 - cos(θ) from going negative when cos(θ) rounds above 1.
//
// Reference: Schlick, "An Inexpensive BRDF Model for Physically-based Rendering" (1994)
//
vec3 fresnel_schlick(vec3 f0, vec3 f90, float cos_theta)
{
    return f0 + (f90 - f0) * pow(clamp(1.0 - cos_theta, 0.0, 1.0), 5.0);
}

float fresnel_schlick(float f0, float f90, float cos_theta)
{
    return f0 + (f90 - f0) * pow(clamp(1.0 - cos_theta, 0.0, 1.0), 5.0);
}

////////////////////////////////////////////////////////////////////////////////
// GEOMETRIC SHADOWING/MASKING (G term, expressed as Visibility V)
////////////////////////////////////////////////////////////////////////////////
//
// Microfacets shadow incoming light and mask outgoing light. Heitz (2014) showed that treating shadowing and masking as
// correlated (both depend on the height of the microfacets) is more accurate:
//
//   G(v,l,α) = 1 / (1 + Λ(v) + Λ(l)),   Λ(m) = (-1 + sqrt(1 + α² * tan²(θ_m))) / 2
//
// The visibility function folds in the BRDF denominator, V = G / (4 * NdotV * NdotL), which cancels common terms:
//
//   V(v,l,α) = 0.5 / (NdotL * sqrt(NdotV² * (1 - α²) + α²) + NdotV * sqrt(NdotL² * (1 - α²) + α²))
//
// Reference: Heitz, "Understanding the Masking-Shadowing Function in Microfacet-Based BRDFs" (2014)
//
float visibility_smith_ggx_correlated(float NdotV, float NdotL, float alpha)
{
    float a2 = alpha * alpha;
    float GGXV = NdotL * sqrt(NdotV * NdotV * (1.0 - a2) + a2);
    float GGXL = NdotV * sqrt(NdotL * NdotL * (1.0 - a2) + a2);
    return 0.5 / (GGXV + GGXL);
}

////////////////////////////////////////////////////////////////////////////////
// NORMAL DISTRIBUTION FUNCTION (D term of Cook-Torrance BRDF)
////////////////////////////////////////////////////////////////////////////////
//
// The proportion of microfacets aligned with H. GGX / Trowbridge-Reitz has a short peak and a long tail, like measured
// materials:
//
//   D_GGX(h,α) = α² / (π * ((N·H)² * (α² - 1) + 1)²)
//
// It is normalized (∫ D(h,α) * (N·H) dω = 1) and approaches a Dirac delta as α -> 0. The form below,
// (NdotH * α² - NdotH) * NdotH + 1, is the same denominator with one multiply fewer.
//
// Reference: Trowbridge & Reitz, "Average Irregularity Representation of a Roughened Surface" (1975)
// Reference: Walter et al., "Microfacet Models for Refraction through Rough Surfaces" (2007)
//
float distribution_ggx(float NdotH, float alpha)
{
    float a2 = alpha * alpha;
    float f = (NdotH * a2 - NdotH) * NdotH + 1.0;
    return a2 / (BRDF_PI * f * f);
}

// The same distribution with 1 - NdotH² taken from the cross product (Lagrange's identity |n × h|² = 1 - (n·h)² for unit
// vectors), which does not cancel when NdotH is close to 1: stable in half precision. Used for the clear coat.
float distribution_ggx(float NdotH, float alpha, vec3 n, vec3 h)
{
    vec3 NxH = cross(n, h);
    float oneMinusNdotHSquared = dot(NxH, NxH);
    float a2 = alpha * alpha;
    float denom = oneMinusNdotHSquared + NdotH * NdotH * a2;
    return a2 / (BRDF_PI * denom * denom);
}

////////////////////////////////////////////////////////////////////////////////
// KELEMEN VISIBILITY (clear coat)
////////////////////////////////////////////////////////////////////////////////
//
//   V_Kelemen(l,h) = 1 / (4 * (L·H)²)
//
// Not height-correlated and not physically based per Heitz, but close to Smith-GGX at the low roughness of a clear coat
// and much cheaper. The 1/4 is the BRDF denominator.
//
// Reference: Kelemen & Szirmay-Kalos, "A Microfacet Based Coupled Specular-Matte BRDF Model" (2001)
// Reference: Filament documentation, "Clear coat model"
//
float visibility_kelemen(float LdotH)
{
    return 0.25 / (LdotH * LdotH);
}

// The clear coat's specular lobe for one light: GGX (cross-product form) x Kelemen x Schlick with f90 = 1
float clear_coat_lobe(float NdotH, float LdotH, float VdotH, float alpha, float f0, vec3 n, vec3 h)
{
    return distribution_ggx(NdotH, alpha, n, h) * visibility_kelemen(LdotH) * fresnel_schlick(f0, 1.0, VdotH);
}

////////////////////////////////////////////////////////////////////////////////
// ANALYTIC ENV BRDF
////////////////////////////////////////////////////////////////////////////////
//
// Karis' fit of the split-sum DFG term, for materials without the DFG lookup table; no caller in Polymer yet.
// https://www.unrealengine.com/blog/physically-based-shading-on-mobile
//
vec3 env_brdf_approx(vec3 specularColor, float roughness, float NoV)
{
    const vec4 c0 = vec4(-1, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1, 0.0425, 1.04, -0.04);
    vec4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * NoV)) * r.x + r.y;
    vec2 AB = vec2(-1.04, 1.04) * a004 + r.zw;
    return specularColor * AB.x + AB.y;
}
