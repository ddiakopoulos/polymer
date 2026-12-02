#pragma once

#ifndef polymer_grid_draw_hpp
#define polymer_grid_draw_hpp

#include "polymer-gfx-gl/gl-renderable-grid.hpp"
#include "polymer-engine/renderer/render-frame.hpp"

#include <cstdint>
#include <limits>

// make_grid_draw: a gl_renderable_grid as a custom_draw for frame_input::custom, drawn with the frame's render view.
// - It is the first translucent draw (sort key INT32_MIN): after every opaque item, before every translucent one, so a
//   translucent surface blends over the grid. Alpha blended, depth tested (LESS) against the scene, no depth write, no cull.
// - The grid is captured by reference and must outlive render().

namespace polymer
{
    inline custom_draw make_grid_draw(gl_renderable_grid & grid, grid_plane plane, float opacity, float units_per_meter)
    {
        custom_draw draw;
        draw.queue = render_queue::translucent;
        draw.sort_key = std::numeric_limits<int32_t>::min();
        draw.raster.cull = cull_mode::none;
        draw.raster.blend = blend_mode::alpha;
        draw.raster.depth_write = false;
        draw.draw = [&grid, plane, opacity, units_per_meter](const draw_context & ctx)
        {
            grid.draw(ctx.view.view, ctx.view.projection, ctx.view.eye, plane, opacity, units_per_meter);
        };
        return draw;
    }
}

#endif // end polymer_grid_draw_hpp
