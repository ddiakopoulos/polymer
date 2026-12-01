#pragma once

#ifndef polymer_gl_render_state_hpp
#define polymer_gl_render_state_hpp

#include "polymer-gfx-gl/gl-api.hpp"

#include <cstdint>

// raster_state: the per-draw raster state a pass applies before it draws.
// - apply_raster_state() sets every field unconditionally, so the previous draw's state never leaks into the next.
// - alpha blending is glBlendFunc(SRC_ALPHA, ONE_MINUS_SRC_ALPHA) with FUNC_ADD (pbr_renderer's translucent pass).
// - A non-zero polygon_offset enables GL_POLYGON_OFFSET_FILL, and GL_POLYGON_OFFSET_LINE too when wireframe is on.
// - line_width above 1 is legal: the context is core but not forward-compatible.
// - Left to each pass: front face, scissor, colour mask, sRGB, multisample, stencil and GL_PROGRAM_POINT_SIZE.
// - Point size is not a field: a point's size comes from the program (gl_PointSize), so render() enables
//   GL_PROGRAM_POINT_SIZE once for all of its passes and the state snapshot restores it (RA14).

namespace polymer
{
    enum class cull_mode : uint32_t { none, back, front };
    enum class blend_mode : uint32_t { opaque, alpha };
    enum class depth_compare : uint32_t { less, lequal, always };

    struct raster_state
    {
        cull_mode cull = cull_mode::back;
        blend_mode blend = blend_mode::opaque;
        depth_compare depth_func = depth_compare::less;   // always: sand's lit pass writes gl_FragDepth
        bool depth_test = true;
        bool depth_write = true;
        bool wireframe = false;                           // with polygon_offset also enables GL_POLYGON_OFFSET_LINE
        float line_width = 1.f;                           // pbd-sandbox constraint lines
        float2 polygon_offset = {0.f, 0.f};
    };

    inline GLenum to_gl_depth_func(depth_compare compare)
    {
        switch (compare)
        {
            case depth_compare::lequal: return GL_LEQUAL;
            case depth_compare::always: return GL_ALWAYS;
            default: return GL_LESS;
        }
    }

    inline void set_gl_capability(GLenum capability, bool enabled)
    {
        if (enabled) glEnable(capability);
        else glDisable(capability);
    }

    inline void apply_raster_state(const raster_state & s)
    {
        set_gl_capability(GL_CULL_FACE, s.cull != cull_mode::none);
        if (s.cull != cull_mode::none) glCullFace(s.cull == cull_mode::front ? GL_FRONT : GL_BACK);

        set_gl_capability(GL_BLEND, s.blend == blend_mode::alpha);
        if (s.blend == blend_mode::alpha)
        {
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glBlendEquation(GL_FUNC_ADD);
        }

        set_gl_capability(GL_DEPTH_TEST, s.depth_test);
        glDepthFunc(to_gl_depth_func(s.depth_func));
        glDepthMask(s.depth_write ? GL_TRUE : GL_FALSE);

        glPolygonMode(GL_FRONT_AND_BACK, s.wireframe ? GL_LINE : GL_FILL);

        const float factor = s.polygon_offset.x;
        const float units = s.polygon_offset.y;
        const bool offset = factor != 0.f || units != 0.f;
        glPolygonOffset(factor, units);
        set_gl_capability(GL_POLYGON_OFFSET_FILL, offset);
        set_gl_capability(GL_POLYGON_OFFSET_LINE, offset && s.wireframe);

        glLineWidth(s.line_width);
    }

} // end namespace polymer

#endif // end polymer_gl_render_state_hpp
