#pragma once

#ifndef polymer_render_frame_hpp
#define polymer_render_frame_hpp

#include "polymer-gfx-gl/gl-api.hpp"
#include "polymer-gfx-gl/gl-render-state.hpp"
#include "polymer-gfx-gl/gl-render-target.hpp"

#include "polymer-engine/renderer/base-material.hpp"
#include "polymer-engine/renderer/uniform-override.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

// What one render() call draws. Asset-free, like base-material.hpp.
// - A draw_item's mesh must stay unchanged until render() returns.
// - ibl_probe::radiance_mips and intensity are carried but not read yet; hemisphere_light and draw_item::color are
//   uploaded (PerFrame, PerObject) but no shader reads them yet.

namespace polymer
{
    namespace next
    {
        struct draw_item
        {
            std::reference_wrapper<gl_mesh> mesh;
            std::reference_wrapper<base_material> material;
            float4x4 world = Identity4x4;
            float4 color = {1.f, 1.f, 1.f, 1.f};
            bool cast_shadow = true;
            bool receive_shadow = true;
            int32_t sort_key = 0;                                                       // jellyfish two-pass bell; editor sort order
            std::optional<std::reference_wrapper<const uniform_override_t>> overrides;   // consumer: the editor
            draw_item(gl_mesh & m, base_material & mat) : mesh(m), material(mat) {}
        };

        struct custom_draw                                                              // meshless or full-screen passes only
        {
            render_queue queue = render_queue::overlay;
            int32_t sort_key = 0;
            raster_state raster;
            std::function<void(const draw_context &)> draw;
        };

        struct directional_light { float3 direction = {0.f, 1.f, 0.f}; float3 color = {1.f, 1.f, 1.f}; float intensity = 1.f; };
        struct point_light { float3 position = {0.f, 0.f, 0.f}; float3 color = {1.f, 1.f, 1.f}; float radius = 1.f; };   // editor
        struct hemisphere_light { float3 up = {0.f, 1.f, 0.f}; float3 sky = {0.f, 0.f, 0.f}; float3 ground = {0.f, 0.f, 0.f}; };

        struct frame_lights
        {
            std::vector<directional_light> directional;                                 // <= 4
            std::vector<point_light> points;                                            // <= 4
            hemisphere_light ambient;
            int32_t shadow_light = 0;                                                   // -1: no shadow
        };

        struct ibl_probe { GLuint irradiance = 0; GLuint radiance = 0; uint32_t radiance_mips = 0; float intensity = 1.f; };

        struct frame_input
        {
            render_view view;
            std::vector<draw_item> items;
            std::vector<custom_draw> custom;
            frame_lights lights;
            ibl_probe ibl;
            float4 clear_color = {0.f, 0.f, 0.f, 1.f};
            float time = 0.f;
        };
    }
}

#endif // end polymer_render_frame_hpp
