#pragma once

#ifndef polymer_gl_render_target_hpp
#define polymer_gl_render_target_hpp

#include "polymer-gfx-gl/gl-api.hpp"

#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

// gl_render_target: a framebuffer and the attachments it owns.
// - Invariant: framebuffer() != 0 <=> storage exists, and size(), samples() and the formats describe it.
// - ensure() with the same arguments makes no GL call. Any change releases and rebuilds every attachment, so callers
//   re-fetch framebuffer(), color() and depth() after each ensure().
// - 1 sample: immutable GL_TEXTURE_2D attachments with LINEAR min/mag, CLAMP_TO_EDGE and MAX_LEVEL 0 (pbr_renderer's
//   eye texture). Any other sampling binds a gl_sampler, which overrides these parameters.
// - samples > 1: multisample renderbuffers, never sampled; color() and depth() then name renderbuffers.
// - An incomplete framebuffer releases the target and throws std::runtime_error.
// - Raw GL names, not gl_handle: a released target returns 0, never a lazily created object. Move-only; assigning a
//   default-constructed target frees it.
//
// draw_fullscreen_triangle(vao): the vertex stage builds the triangle from gl_VertexID (assets/shaders/fullscreen_vert.glsl).
// VAOs are per context (the material editor runs a second one), so each renderer or post chain owns its VAO (RA13).

namespace polymer
{
    // Creates the attachment and attaches it: a texture at 1 sample, a multisample renderbuffer above
    inline GLuint create_render_attachment(GLuint framebuffer, GLenum attachment, const int2 & size, uint32_t samples, GLenum format)
    {
        GLuint name = 0;
        if (samples > 1)
        {
            glCreateRenderbuffers(1, &name);
            glNamedRenderbufferStorageMultisample(name, static_cast<GLsizei>(samples), format, size.x, size.y);
            glNamedFramebufferRenderbuffer(framebuffer, attachment, GL_RENDERBUFFER, name);
            return name;
        }
        glCreateTextures(GL_TEXTURE_2D, 1, &name);
        glTextureStorage2D(name, 1, format, size.x, size.y);
        glTextureParameteri(name, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTextureParameteri(name, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTextureParameteri(name, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTextureParameteri(name, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTextureParameteri(name, GL_TEXTURE_MAX_LEVEL, 0);
        glNamedFramebufferTexture(framebuffer, attachment, name, 0);
        return name;
    }

    inline void destroy_render_attachment(GLuint name, uint32_t samples)
    {
        if (name == 0) return;
        if (samples > 1) glDeleteRenderbuffers(1, &name);
        else glDeleteTextures(1, &name);
    }

    struct render_view
    {
        float4x4 view = Identity4x4;
        float4x4 projection = Identity4x4;
        float3 eye = {0.f, 0.f, 0.f};
        float near_clip = 0.f;
        float far_clip = 0.f;
    };

    // rect = (x, y, width, height) inside framebuffer
    struct output_target { GLuint framebuffer = 0; int4 rect = {0, 0, 0, 0}; };

    class gl_render_target
    {
        GLuint fbo = 0;
        std::vector<GLuint> color_names;
        GLuint depth_name = 0;
        int2 target_size = {0, 0};
        uint32_t sample_count = 0;
        std::vector<GLenum> target_color_formats;
        GLenum target_depth_format = 0;

    public:

        gl_render_target() = default;
        ~gl_render_target() { release(); }
        gl_render_target(const gl_render_target &) = delete;
        gl_render_target & operator = (const gl_render_target &) = delete;
        gl_render_target(gl_render_target && r) { *this = std::move(r); }

        gl_render_target & operator = (gl_render_target && r)
        {
            std::swap(fbo, r.fbo);
            std::swap(color_names, r.color_names);
            std::swap(depth_name, r.depth_name);
            std::swap(target_size, r.target_size);
            std::swap(sample_count, r.sample_count);
            std::swap(target_color_formats, r.target_color_formats);
            std::swap(target_depth_format, r.target_depth_format);
            return *this;
        }

        // Colour i at COLOR_ATTACHMENTi, all of them draw buffers; depth_format 0 = no depth attachment
        void ensure(const int2 & size, uint32_t samples, const std::vector<GLenum> & color_formats, GLenum depth_format)
        {
            if (fbo != 0 && size == target_size && samples == sample_count && color_formats == target_color_formats && depth_format == target_depth_format) return;
            release();

            glCreateFramebuffers(1, &fbo);
            std::vector<GLenum> draw_buffers;
            for (size_t i = 0; i < color_formats.size(); ++i)
            {
                const GLenum attachment = GL_COLOR_ATTACHMENT0 + static_cast<GLenum>(i);
                color_names.push_back(create_render_attachment(fbo, attachment, size, samples, color_formats[i]));
                draw_buffers.push_back(attachment);
            }
            glNamedFramebufferDrawBuffers(fbo, static_cast<GLsizei>(draw_buffers.size()), draw_buffers.data());
            if (depth_format != 0) depth_name = create_render_attachment(fbo, GL_DEPTH_ATTACHMENT, size, samples, depth_format);

            target_size = size;
            sample_count = samples;
            target_color_formats = color_formats;
            target_depth_format = depth_format;

            if (glCheckNamedFramebufferStatus(fbo, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            {
                release();
                throw std::runtime_error("gl_render_target: incomplete framebuffer");
            }
        }

        void release()
        {
            if (fbo != 0) glDeleteFramebuffers(1, &fbo);
            for (const GLuint name : color_names) destroy_render_attachment(name, sample_count);
            destroy_render_attachment(depth_name, sample_count);
            fbo = 0;
            color_names.clear();
            depth_name = 0;
            target_size = {0, 0};
            sample_count = 0;
            target_color_formats.clear();
            target_depth_format = 0;
        }

        // dst has the same size and depth format. Colour 0 (the read buffer) goes to every draw buffer of dst, so this is
        // meant for single-colour targets. Blits obey the scissor test.
        void resolve_to(const gl_render_target & dst) const
        {
            glBlitNamedFramebuffer(fbo, dst.fbo, 0, 0, target_size.x, target_size.y, 0, 0, target_size.x, target_size.y, GL_COLOR_BUFFER_BIT, GL_LINEAR);
            glBlitNamedFramebuffer(fbo, dst.fbo, 0, 0, target_size.x, target_size.y, 0, 0, target_size.x, target_size.y, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
        }

        GLuint framebuffer() const { return fbo; }
        GLuint color(uint32_t index = 0) const { return index < color_names.size() ? color_names[index] : 0; }
        GLuint depth() const { return depth_name; }
        int2 size() const { return target_size; }
        uint32_t samples() const { return sample_count; }
    };

    // Unbinds afterwards, as gl_mesh::draw_elements does
    inline void draw_fullscreen_triangle(GLuint vao)
    {
        glBindVertexArray(vao);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindVertexArray(0);
    }

} // end namespace polymer

#endif // end polymer_gl_render_target_hpp
