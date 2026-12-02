#pragma once

#ifndef polymer_unlit_material_hpp
#define polymer_unlit_material_hpp

#include "polymer-gfx-gl/gl-api.hpp"
#include "polymer-gfx-gl/gl-shader-assembly.hpp"

#include "polymer-engine/renderer/base-material.hpp"

#include <stdexcept>
#include <string>

// The unlit material (RENDERER_REVIEW.md §7.2): colour = the mesh's vec4 vertex colour x the item colour, no lighting.
// For GL_LINES, GL_POINTS and triangle meshes; renderer/unlit_vert.glsl + unlit_frag.glsl. Asset-free like the core.
// - vertex_color false reads every vertex colour as (1, 1, 1, 1), and the item colour passes exactly. A mesh without a
//   colour stream needs it: a disabled attribute reads (0, 0, 0, 1). A vertex colour is interpolated, so it can differ
//   from the uploaded value by about 2^-11 relative (measured on the RTX 5080), far below an 8-bit step.
// - point_size is gl_PointSize in pixels (render() enables GL_PROGRAM_POINT_SIZE).
// - Raster and queue keep base_material's defaults; each use sets its own (debug_draw: overlay, blended, no depth write).
// - The constructor compiles the program from the Polymer asset directory, so a GL context must be current.

namespace polymer
{
    inline gl_shader compile_unlit_program(const std::string & polymer_asset_dir)
    {
        const std::string renderer_dir = polymer_asset_dir + "/shaders/renderer";
        try
        {
            return gl_shader(assemble_shader_source({renderer_dir + "/unlit_vert.glsl"}, {renderer_dir}, {}).text,
                             assemble_shader_source({renderer_dir + "/unlit_frag.glsl"}, {renderer_dir}, {}).text);
        }
        catch (const std::exception & e)
        {
            throw std::runtime_error("unlit_material: " + std::string(e.what()));
        }
    }

    struct unlit_material : public base_material
    {
        bool vertex_color = true;
        float point_size = 1.f;
        gl_shader program;

        explicit unlit_material(const std::string & polymer_asset_dir) : program(compile_unlit_program(polymer_asset_dir)) {}

        gl_shader & bind(const draw_item &, const draw_context &) override
        {
            program.uniform("u_vertex_color", vertex_color ? 1 : 0);
            program.uniform("u_point_size", point_size);
            return program;
        }
    };
}

#endif // end polymer_unlit_material_hpp
