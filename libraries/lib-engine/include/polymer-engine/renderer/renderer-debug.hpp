#pragma once

#ifndef polymer_renderer_debug_hpp
#define polymer_renderer_debug_hpp

#include "polymer-core/math/math-core.hpp"
#include "polymer-core/tools/geometry.hpp"
#include "polymer-core/tools/oriented-bounding-box.hpp"

#include "polymer-gfx-gl/gl-api.hpp"
#include "polymer-gfx-gl/gl-mesh-util.hpp"

#include "polymer-engine/renderer/render-frame.hpp"
#include "polymer-engine/renderer/unlit-material.hpp"

#include <array>
#include <cstdint>
#include <string>

// debug_draw (RENDERER_REVIEW.md §5.6): a batch of coloured world-space lines that a renderer-core client submits as
// one overlay draw_item. Asset- and ECS-free; text stays in ImGui.
// - line, box, obb and frustum append segments (two vertices, a vec4 colour each) to a CPU list.
// - submit() uploads the list in place into one GL_LINES mesh and appends one item with the unlit material: overlay
//   queue, alpha blend, no depth write, depth tested or drawn on top. The policy belongs to the batch (one material), so
//   the last submit() before render() sets it. An empty batch appends nothing.
// - The mesh must stay unchanged until render() returns: submit(), render(), then clear().
// - The constructor compiles the unlit program, so a GL context must be current; a batch belongs to that context.
// Corners: corner i of a box, an OBB or a frustum sits at local (i & 1, i & 2, i & 4) of its cube, bit set = the + side
// (+x, +y, +z of an OBB's frame; NDC +1 of a frustum, so corners 0-3 lie on the near plane).

namespace polymer
{
    inline std::array<float3, 8> aabb_corners(const aabb_3d & bounds)
    {
        const float3 lo = bounds.min();
        const float3 hi = bounds.max();
        std::array<float3, 8> corners;
        for (uint32_t i = 0; i < 8; ++i)
        {
            corners[i] = float3((i & 1) ? float(hi.x) : float(lo.x), (i & 2) ? float(hi.y) : float(lo.y), (i & 4) ? float(hi.z) : float(lo.z));
        }
        return corners;
    }

    inline float3 unit_cube_corner(uint32_t i)
    {
        return float3((i & 1) ? 1.f : -1.f, (i & 2) ? 1.f : -1.f, (i & 4) ? 1.f : -1.f);
    }

    inline std::array<float3, 8> obb_corners(const oriented_bounding_box & box)
    {
        std::array<float3, 8> corners;
        for (uint32_t i = 0; i < 8; ++i) corners[i] = box.center + qrot(box.orientation, box.half_ext * unit_cube_corner(i));
        return corners;
    }

    // The world corners of the clip volume of view_proj (GL clip space, NDC z in [-1, 1])
    inline std::array<float3, 8> frustum_corners(const float4x4 & view_proj)
    {
        const float4x4 inverse_view_proj = inverse(view_proj);
        std::array<float3, 8> corners;
        for (uint32_t i = 0; i < 8; ++i) corners[i] = transform_coord(inverse_view_proj, unit_cube_corner(i));
        return corners;
    }

    class debug_draw
    {
        geometry lines;         // vertices and colors, two per segment
        gl_mesh mesh;
        unlit_material material;

        void hexahedron(const std::array<float3, 8> & corners, const float4 & color)
        {
            const uint32_t edges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
            for (const uint32_t (&e)[2] : edges) line(corners[e[0]], corners[e[1]], color);
        }

    public:

        explicit debug_draw(const std::string & polymer_asset_dir) : material(polymer_asset_dir)
        {
            material.queue = render_queue::overlay;
            material.raster.blend = blend_mode::alpha;
            material.raster.depth_write = false;
            mesh.set_non_indexed(GL_LINES);
        }

        void line(const float3 & a, const float3 & b, const float4 & color)
        {
            lines.vertices.push_back(a);
            lines.vertices.push_back(b);
            lines.colors.push_back(color);
            lines.colors.push_back(color);
        }

        void box(const aabb_3d & bounds, const float4 & color) { hexahedron(aabb_corners(bounds), color); }
        void obb(const oriented_bounding_box & box, const float4 & color) { hexahedron(obb_corners(box), color); }
        void frustum(const float4x4 & view_proj, const float4 & color) { hexahedron(frustum_corners(view_proj), color); }

        void submit(frame_input & frame, bool depth_tested)
        {
            if (lines.vertices.empty()) return;
            update_mesh_from_geometry(mesh, lines, GL_DYNAMIC_DRAW);
            material.raster.depth_test = depth_tested;
            draw_item item(mesh, material);
            item.cast_shadow = false;
            item.receive_shadow = false;
            frame.items.push_back(item);
        }

        void clear()
        {
            lines.vertices.clear();
            lines.colors.clear();
        }

        size_t segment_count() const { return lines.vertices.size() / 2; }
    };
}

#endif // end polymer_renderer_debug_hpp
