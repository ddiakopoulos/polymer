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

    // gl_state_snapshot: the state render() restores on exit (RENDERER_REVIEW.md §5.4), read with raw glGet* calls.
    // - Blend enable, blend functions, equations and colour mask are read for draw buffer 0 and restored on every draw buffer.
    // - Restore binds unit 0's 2D texture and sampler 0 on units [0, sampler_units). Textures on the other units and UBO
    //   bindings stay as the frame left them. A saved 2D binding of 0 unbinds every target on unit 0 (glBindTextureUnit).
    // - Neither function changes GL_ACTIVE_TEXTURE: capture selects unit 0 and selects the saved unit again (core 4.5 has
    //   no indexed query for a unit's texture binding), and restore binds through glBindTextureUnit.
    struct gl_state_snapshot
    {
        GLint draw_framebuffer = 0;
        GLint read_framebuffer = 0;
        GLint viewport[4] = {0, 0, 0, 0};
        GLint scissor_box[4] = {0, 0, 0, 0};
        bool scissor_test = false;

        bool depth_test = false;
        GLint depth_func = GL_LESS;
        GLboolean depth_write = GL_TRUE;

        bool blend = false;
        GLint blend_src_rgb = GL_ONE;
        GLint blend_dst_rgb = GL_ZERO;
        GLint blend_src_alpha = GL_ONE;
        GLint blend_dst_alpha = GL_ZERO;
        GLint blend_equation_rgb = GL_FUNC_ADD;
        GLint blend_equation_alpha = GL_FUNC_ADD;

        bool cull = false;
        GLint cull_face = GL_BACK;
        GLint front_face = GL_CCW;

        GLint polygon_mode = GL_FILL;
        bool polygon_offset_fill = false;
        bool polygon_offset_line = false;
        GLfloat polygon_offset_factor = 0.f;
        GLfloat polygon_offset_units = 0.f;
        GLfloat line_width = 1.f;

        bool framebuffer_srgb = false;
        bool multisample = true;
        bool program_point_size = false;
        bool stencil_test = false;
        GLboolean color_mask[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};

        GLint program = 0;
        GLint vertex_array = 0;
        GLint pixel_pack_buffer = 0;
        GLint texture_2d_unit0 = 0;
    };

    inline gl_state_snapshot capture_gl_state()
    {
        gl_state_snapshot s;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &s.draw_framebuffer);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &s.read_framebuffer);
        glGetIntegerv(GL_VIEWPORT, s.viewport);
        glGetIntegerv(GL_SCISSOR_BOX, s.scissor_box);
        s.scissor_test = glIsEnabled(GL_SCISSOR_TEST) == GL_TRUE;

        s.depth_test = glIsEnabled(GL_DEPTH_TEST) == GL_TRUE;
        glGetIntegerv(GL_DEPTH_FUNC, &s.depth_func);
        glGetBooleanv(GL_DEPTH_WRITEMASK, &s.depth_write);

        s.blend = glIsEnabled(GL_BLEND) == GL_TRUE;
        glGetIntegerv(GL_BLEND_SRC_RGB, &s.blend_src_rgb);
        glGetIntegerv(GL_BLEND_DST_RGB, &s.blend_dst_rgb);
        glGetIntegerv(GL_BLEND_SRC_ALPHA, &s.blend_src_alpha);
        glGetIntegerv(GL_BLEND_DST_ALPHA, &s.blend_dst_alpha);
        glGetIntegerv(GL_BLEND_EQUATION_RGB, &s.blend_equation_rgb);
        glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &s.blend_equation_alpha);

        s.cull = glIsEnabled(GL_CULL_FACE) == GL_TRUE;
        glGetIntegerv(GL_CULL_FACE_MODE, &s.cull_face);
        glGetIntegerv(GL_FRONT_FACE, &s.front_face);

        GLint polygon_mode[2] = {GL_FILL, GL_FILL};
        glGetIntegerv(GL_POLYGON_MODE, polygon_mode);
        s.polygon_mode = polygon_mode[0];
        s.polygon_offset_fill = glIsEnabled(GL_POLYGON_OFFSET_FILL) == GL_TRUE;
        s.polygon_offset_line = glIsEnabled(GL_POLYGON_OFFSET_LINE) == GL_TRUE;
        glGetFloatv(GL_POLYGON_OFFSET_FACTOR, &s.polygon_offset_factor);
        glGetFloatv(GL_POLYGON_OFFSET_UNITS, &s.polygon_offset_units);
        glGetFloatv(GL_LINE_WIDTH, &s.line_width);

        s.framebuffer_srgb = glIsEnabled(GL_FRAMEBUFFER_SRGB) == GL_TRUE;
        s.multisample = glIsEnabled(GL_MULTISAMPLE) == GL_TRUE;
        s.program_point_size = glIsEnabled(GL_PROGRAM_POINT_SIZE) == GL_TRUE;
        s.stencil_test = glIsEnabled(GL_STENCIL_TEST) == GL_TRUE;
        glGetBooleanv(GL_COLOR_WRITEMASK, s.color_mask);

        glGetIntegerv(GL_CURRENT_PROGRAM, &s.program);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &s.vertex_array);
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &s.pixel_pack_buffer);

        GLint active_texture = GL_TEXTURE0;
        glGetIntegerv(GL_ACTIVE_TEXTURE, &active_texture);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &s.texture_2d_unit0);
        glActiveTexture(static_cast<GLenum>(active_texture));
        return s;
    }

    inline void restore_gl_state(const gl_state_snapshot & s, GLuint sampler_units)
    {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(s.draw_framebuffer));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(s.read_framebuffer));
        glViewport(s.viewport[0], s.viewport[1], s.viewport[2], s.viewport[3]);
        glScissor(s.scissor_box[0], s.scissor_box[1], s.scissor_box[2], s.scissor_box[3]);
        set_gl_capability(GL_SCISSOR_TEST, s.scissor_test);

        set_gl_capability(GL_DEPTH_TEST, s.depth_test);
        glDepthFunc(static_cast<GLenum>(s.depth_func));
        glDepthMask(s.depth_write);

        set_gl_capability(GL_BLEND, s.blend);
        glBlendFuncSeparate(static_cast<GLenum>(s.blend_src_rgb), static_cast<GLenum>(s.blend_dst_rgb), static_cast<GLenum>(s.blend_src_alpha), static_cast<GLenum>(s.blend_dst_alpha));
        glBlendEquationSeparate(static_cast<GLenum>(s.blend_equation_rgb), static_cast<GLenum>(s.blend_equation_alpha));

        set_gl_capability(GL_CULL_FACE, s.cull);
        glCullFace(static_cast<GLenum>(s.cull_face));
        glFrontFace(static_cast<GLenum>(s.front_face));

        glPolygonMode(GL_FRONT_AND_BACK, static_cast<GLenum>(s.polygon_mode));
        set_gl_capability(GL_POLYGON_OFFSET_FILL, s.polygon_offset_fill);
        set_gl_capability(GL_POLYGON_OFFSET_LINE, s.polygon_offset_line);
        glPolygonOffset(s.polygon_offset_factor, s.polygon_offset_units);
        glLineWidth(s.line_width);

        set_gl_capability(GL_FRAMEBUFFER_SRGB, s.framebuffer_srgb);
        set_gl_capability(GL_MULTISAMPLE, s.multisample);
        set_gl_capability(GL_PROGRAM_POINT_SIZE, s.program_point_size);
        set_gl_capability(GL_STENCIL_TEST, s.stencil_test);
        glColorMask(s.color_mask[0], s.color_mask[1], s.color_mask[2], s.color_mask[3]);

        glUseProgram(static_cast<GLuint>(s.program));
        glBindVertexArray(static_cast<GLuint>(s.vertex_array));
        glBindBuffer(GL_PIXEL_PACK_BUFFER, static_cast<GLuint>(s.pixel_pack_buffer));
        glBindTextureUnit(0, static_cast<GLuint>(s.texture_2d_unit0));
        glBindSamplers(0, static_cast<GLsizei>(sampler_units), nullptr);
    }

} // end namespace polymer

#endif // end polymer_gl_render_state_hpp
