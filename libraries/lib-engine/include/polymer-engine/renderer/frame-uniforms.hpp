#pragma once

#ifndef polymer_frame_uniforms_hpp
#define polymer_frame_uniforms_hpp

#include "polymer-core/math/math-common.hpp"

#include <cstdint>

// std140 mirrors of the uniform blocks in assets/shaders/renderer/renderer_bindings.glsl, which the renderer core
// uploads once per frame (PerFrame), per view (PerView) and per draw item (PerObject). Every member is 4-byte sized and
// already on its std140 offset, so the structs need no alignment attributes. The renderer gate compares each member's
// GL_UNIFORM_OFFSET with offsetof and each GL_UNIFORM_BLOCK_DATA_SIZE with sizeof: change the GLSL and these together.

namespace polymer
{
    namespace next
    {
        namespace frame_uniforms
        {
            constexpr uint32_t max_directional_lights = 4;
            constexpr uint32_t max_point_lights = 4;
            constexpr uint32_t num_cascades = 2;

            constexpr uint32_t per_frame_binding = 0;
            constexpr uint32_t per_view_binding = 1;
            constexpr uint32_t per_object_binding = 2;

            struct directional_light_block { float4 direction; float4 color; };    // color.w = intensity
            struct point_light_block { float4 position; float4 color; };            // position.w = radius

            struct per_frame
            {
                directional_light_block directional[max_directional_lights];
                point_light_block points[max_point_lights];
                float4 hemisphere_up;
                float4 hemisphere_sky;
                float4 hemisphere_ground;
                float4x4 cascade_view_proj[num_cascades];
                float4 cascade_split[num_cascades];        // x = near, y = far split (view-space depth)
                int32_t directional_count;
                int32_t point_count;
                int32_t shadow_light;                       // the directional light with this frame's shadow map; -1 = none
                int32_t shadow_filter;                      // shadow_filter (renderer-core.hpp): 0 hard, 1 PCF 3x3
                float shadow_bias;                          // subtracted from the receiver's light-space depth
                float time;
                float2 render_size;
                float2 inv_render_size;
                float2 pad;
            };

            struct per_view
            {
                float4x4 view;
                float4x4 projection;
                float4x4 view_proj;
                float4x4 inv_view_proj;
                float4 eye;
                float near_clip;
                float far_clip;
                float2 pad;
            };

            struct per_object
            {
                float4x4 model;
                float4x4 model_it;
                float4x4 model_view;
                float4 color;
                float receive_shadow;
                float pad[3];
            };

            static_assert(sizeof(directional_light_block) == 32 && sizeof(point_light_block) == 32, "std140: a light is two vec4");
            static_assert(sizeof(per_frame) == 512, "std140: PerFrame is 512 bytes");
            static_assert(sizeof(per_view) == 288, "std140: PerView is 288 bytes");
            static_assert(sizeof(per_object) == 224, "std140: PerObject is 224 bytes");
        }
    }
}

#endif // end polymer_frame_uniforms_hpp
