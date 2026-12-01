#pragma once

#ifndef polymer_base_material_hpp
#define polymer_base_material_hpp

#include "polymer-gfx-gl/gl-api.hpp"
#include "polymer-gfx-gl/gl-render-state.hpp"
#include "polymer-gfx-gl/gl-render-target.hpp"

#include <cstdint>

// The renderer core's material interface. Asset-free: it never includes object.hpp, ecs/, asset/, material.hpp,
// shader*.hpp or logging.
// - bind() sets the program's uniforms, binds the material's own textures on units 0-15 and returns the program.
//   The core makes the returned program current before it draws; units 16-22 belong to the frame.
// - polymer::next holds the core's final names until the old renderer is deleted and they move into polymer.

namespace polymer
{
    namespace next
    {
        enum class render_queue : uint32_t { background, opaque, translucent, overlay };

        struct draw_item;

        struct draw_context { render_view view; int2 render_size = {0, 0}; float time = 0.f; };

        struct base_material
        {
            raster_state raster;
            render_queue queue = render_queue::opaque;
            bool cast_shadows = true;
            bool reads_scene_color = false;                 // consumer: bubble
            virtual ~base_material() = default;
            virtual gl_shader & bind(const draw_item & item, const draw_context & ctx) = 0;
        };
    }
}

#endif // end polymer_base_material_hpp
