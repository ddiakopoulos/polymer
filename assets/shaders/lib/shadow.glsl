// Cascaded directional shadow lookup on a compare sampler (the renderer core binds it on unit 16: LEQUAL, LINEAR, so
// every tap is a hardware 2x2 PCF, CLAMP_TO_BORDER with border depth 1). Include-only: no #version and no uniform
// block; NUM_CASCADES comes from the includer. Returns 1 = shadowed, 0 = lit.

const int SHADOW_FILTER_HARD = 0;       // renderer-core.hpp shadow_filter::hard; any other value is shadow_filter::pcf3x3

// world_position: the receiver, already offset along its normal and the light; view_depth: -z in view space;
// cascade_split[i]: x = near, y = far (view-space depth); bias moves the receiver's light-space depth towards the light
float cascaded_shadow(sampler2DArrayShadow shadow_map, vec3 world_position, float view_depth, mat4 cascade_view_proj[NUM_CASCADES],
                      vec4 cascade_split[NUM_CASCADES], int filter_mode, float bias)
{
    // Every cascade whose split holds the depth, summed: outside all of them the matrix is zero and the coordinates are NaN
    mat4 view_proj = mat4(0.0);
    float layer = 0.0;
    for (int i = 0; i < NUM_CASCADES; ++i)
    {
        float weight = step(cascade_split[i].x, view_depth) * step(view_depth, cascade_split[i].y);
        view_proj += cascade_view_proj[i] * weight;
        layer += float(i) * weight;
    }

    vec4 light_position = view_proj * vec4(world_position, 1.0);
    vec3 coords = (light_position.xyz / light_position.w) / 2.0 + 0.5;

    // Written so that NaN fails it: a plain range test would let NaN through and shadow everything without cascades
    if (!(coords.z > 0.0 && coords.x > 0.0 && coords.y > 0.0 && coords.x <= 1.0 && coords.y <= 1.0)) return 0.0;

    float reference = coords.z - bias;
    if (filter_mode == SHADOW_FILTER_HARD) return 1.0 - texture(shadow_map, vec4(coords.xy, layer, reference));

    float texel = 1.0 / float(textureSize(shadow_map, 0).x);
    float lit = 0.0;
    for (int x = -1; x <= 1; ++x)
    {
        for (int y = -1; y <= 1; ++y) lit += texture(shadow_map, vec4(coords.xy + vec2(x, y) * texel, layer, reference));
    }
    return 1.0 - lit / 9.0;
}
