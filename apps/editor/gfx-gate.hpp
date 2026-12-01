#pragma once

#ifndef polymer_editor_gfx_gate_hpp
#define polymer_editor_gfx_gate_hpp

#include "polymer-gfx-gl/gl-api.hpp"
#include "polymer-gfx-gl/gl-render-target.hpp"
#include "polymer-gfx-gl/gl-render-state.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>

// The gfx gate (RENDERER_REVIEW.md §13 PC2), run by `polymer-scene-editor --gfx-gate` on the editor's context: every
// gfx-gl primitive is exercised and its result read back with raw glGet* calls. Prints one line per failure and
// `[gfx-gate] N passed, M failed`; true when nothing failed.

struct gfx_gate_tally
{
    uint32_t passed = 0;
    uint32_t failed = 0;
};

inline void gfx_gate_check(gfx_gate_tally & tally, bool ok, const std::string & what)
{
    if (ok) ++tally.passed;
    else
    {
        ++tally.failed;
        std::printf("[gfx-gate] FAIL %s\n", what.c_str());
    }
}

inline GLint gfx_gate_texture_parameter(GLuint texture, GLenum name) { GLint value = 0; glGetTextureParameteriv(texture, name, &value); return value; }
inline GLint gfx_gate_level_parameter(GLuint texture, GLenum name) { GLint value = 0; glGetTextureLevelParameteriv(texture, 0, name, &value); return value; }
inline GLint gfx_gate_sampler_parameter(GLuint sampler, GLenum name) { GLint value = 0; glGetSamplerParameteriv(sampler, name, &value); return value; }

inline bool gfx_gate_all_equal(const std::vector<float> & values, const std::vector<float> & pattern)
{
    for (size_t i = 0; i < values.size(); ++i) if (values[i] != pattern[i % pattern.size()]) return false;
    return true;
}

// A texture that allocate() made carries no parameters: the GL defaults of a new name
inline bool gfx_gate_default_parameters(GLuint texture)
{
    return gfx_gate_texture_parameter(texture, GL_TEXTURE_MIN_FILTER) == GL_NEAREST_MIPMAP_LINEAR && gfx_gate_texture_parameter(texture, GL_TEXTURE_MAG_FILTER) == GL_LINEAR &&
           gfx_gate_texture_parameter(texture, GL_TEXTURE_WRAP_S) == GL_REPEAT && gfx_gate_texture_parameter(texture, GL_TEXTURE_WRAP_T) == GL_REPEAT;
}

// gl_texture_2d_array, gl_texture_2d::allocate and setup(), gl_sampler
inline void gfx_gate_textures(gfx_gate_tally & tally)
{
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);   // glGetTextureImage writes client memory
    glPixelStorei(GL_PACK_ALIGNMENT, 4);

    {
        gl_texture_2d_array array;
        gfx_gate_check(tally, static_cast<GLuint>(array) == 0, "texture_2d_array: no name before allocate");
        array.allocate(4, 4, 2, GL_DEPTH_COMPONENT32F, 1);
        gfx_gate_check(tally, gfx_gate_texture_parameter(array, GL_TEXTURE_TARGET) == GL_TEXTURE_2D_ARRAY, "texture_2d_array: target GL_TEXTURE_2D_ARRAY");
        gfx_gate_check(tally, gfx_gate_level_parameter(array, GL_TEXTURE_INTERNAL_FORMAT) == GL_DEPTH_COMPONENT32F, "texture_2d_array: format D32F");
        gfx_gate_check(tally, gfx_gate_level_parameter(array, GL_TEXTURE_WIDTH) == 4 && gfx_gate_level_parameter(array, GL_TEXTURE_HEIGHT) == 4 && gfx_gate_level_parameter(array, GL_TEXTURE_DEPTH) == 2, "texture_2d_array: 4x4, 2 layers");
        gfx_gate_check(tally, gfx_gate_texture_parameter(array, GL_TEXTURE_IMMUTABLE_FORMAT) == GL_TRUE && gfx_gate_texture_parameter(array, GL_TEXTURE_IMMUTABLE_LEVELS) == 1, "texture_2d_array: immutable, 1 level");
        gfx_gate_check(tally, gfx_gate_default_parameters(array), "texture_2d_array: allocate sets no parameters");

        GLuint framebuffer = 0;
        glCreateFramebuffers(1, &framebuffer);
        glNamedFramebufferTexture(framebuffer, GL_DEPTH_ATTACHMENT, array, 0);
        GLint layered = 0;
        glGetNamedFramebufferAttachmentParameteriv(framebuffer, GL_DEPTH_ATTACHMENT, GL_FRAMEBUFFER_ATTACHMENT_LAYERED, &layered);
        gfx_gate_check(tally, layered == GL_TRUE && glCheckNamedFramebufferStatus(framebuffer, GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "texture_2d_array: layered depth attachment is complete");
        glDeleteFramebuffers(1, &framebuffer);

        // A recycled name would pass a name comparison alone: the cleared marker must survive too
        const float marker = 0.25f;
        glClearTexImage(array, 0, GL_DEPTH_COMPONENT, GL_FLOAT, &marker);
        const GLuint name = array;
        array.allocate(4, 4, 2, GL_DEPTH_COMPONENT32F, 1);
        std::vector<float> texels(4 * 4 * 2, 0.0f);
        glGetTextureImage(array, 0, GL_DEPTH_COMPONENT, GL_FLOAT, static_cast<GLsizei>(texels.size() * sizeof(float)), texels.data());
        gfx_gate_check(tally, static_cast<GLuint>(array) == name && gfx_gate_all_equal(texels, {marker}), "texture_2d_array: the same arguments keep the name and its contents");

        array.allocate(8, 6, 3, GL_DEPTH_COMPONENT32F, 1);
        gfx_gate_check(tally, gfx_gate_level_parameter(array, GL_TEXTURE_WIDTH) == 8 && gfx_gate_level_parameter(array, GL_TEXTURE_HEIGHT) == 6 && gfx_gate_level_parameter(array, GL_TEXTURE_DEPTH) == 3, "texture_2d_array: a new size reallocates (8x6, 3 layers)");
    }

    {
        gl_texture_2d texture;
        texture.allocate(8, 6, GL_RGBA16F, 3);
        gfx_gate_check(tally, gfx_gate_level_parameter(texture, GL_TEXTURE_INTERNAL_FORMAT) == GL_RGBA16F, "texture_2d allocate: format RGBA16F");
        gfx_gate_check(tally, gfx_gate_level_parameter(texture, GL_TEXTURE_WIDTH) == 8 && gfx_gate_level_parameter(texture, GL_TEXTURE_HEIGHT) == 6, "texture_2d allocate: 8x6");
        gfx_gate_check(tally, gfx_gate_texture_parameter(texture, GL_TEXTURE_IMMUTABLE_FORMAT) == GL_TRUE && gfx_gate_texture_parameter(texture, GL_TEXTURE_IMMUTABLE_LEVELS) == 3, "texture_2d allocate: immutable, 3 levels");
        gfx_gate_check(tally, gfx_gate_default_parameters(texture), "texture_2d allocate: sets no parameters");

        const std::vector<float> marker = {0.25f, 0.5f, 0.75f, 1.0f};
        glClearTexImage(texture, 0, GL_RGBA, GL_FLOAT, marker.data());
        const GLuint name = texture;
        texture.allocate(8, 6, GL_RGBA16F, 3);
        std::vector<float> texels(8 * 6 * 4, 0.0f);
        glGetTextureImage(texture, 0, GL_RGBA, GL_FLOAT, static_cast<GLsizei>(texels.size() * sizeof(float)), texels.data());
        gfx_gate_check(tally, static_cast<GLuint>(texture) == name && gfx_gate_all_equal(texels, marker), "texture_2d allocate: the same arguments keep the name and its contents");

        texture.allocate(16, 12, GL_RGBA16F, 1);
        gfx_gate_check(tally, gfx_gate_level_parameter(texture, GL_TEXTURE_WIDTH) == 16 && gfx_gate_level_parameter(texture, GL_TEXTURE_HEIGHT) == 12 && gfx_gate_texture_parameter(texture, GL_TEXTURE_IMMUTABLE_LEVELS) == 1, "texture_2d allocate: a new size reallocates (16x12, 1 level)");
    }

    {
        gl_texture_2d texture;
        const std::vector<uint8_t> grey(4 * 4 * 4, 128);
        texture.setup(4, 4, GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, grey.data());
        gfx_gate_check(tally, gfx_gate_level_parameter(texture, GL_TEXTURE_INTERNAL_FORMAT) == GL_RGBA8 && gfx_gate_texture_parameter(texture, GL_TEXTURE_IMMUTABLE_LEVELS) == 1, "texture_2d setup: RGBA8, 1 level");
        gfx_gate_check(tally, gfx_gate_texture_parameter(texture, GL_TEXTURE_MIN_FILTER) == GL_LINEAR && gfx_gate_texture_parameter(texture, GL_TEXTURE_MAG_FILTER) == GL_LINEAR, "texture_2d setup: LINEAR");
        gfx_gate_check(tally, gfx_gate_texture_parameter(texture, GL_TEXTURE_WRAP_S) == GL_REPEAT && gfx_gate_texture_parameter(texture, GL_TEXTURE_WRAP_T) == GL_REPEAT, "texture_2d setup: REPEAT");

        const GLuint name = texture;
        const std::vector<uint8_t> white(4 * 4 * 4, 255);
        texture.setup(4, 4, GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, white.data());
        std::vector<uint8_t> texels(4 * 4 * 4, 0);
        glGetTextureImage(texture, 0, GL_RGBA, GL_UNSIGNED_BYTE, static_cast<GLsizei>(texels.size()), texels.data());
        gfx_gate_check(tally, static_cast<GLuint>(texture) == name && texels == white, "texture_2d setup: a re-upload keeps the name and writes the pixels");

        texture.setup(4, 4, GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, white.data(), true);
        gfx_gate_check(tally, gfx_gate_texture_parameter(texture, GL_TEXTURE_IMMUTABLE_LEVELS) == 3 && gfx_gate_texture_parameter(texture, GL_TEXTURE_MIN_FILTER) == GL_LINEAR_MIPMAP_LINEAR, "texture_2d setup: mipmapped, 3 levels, LINEAR_MIPMAP_LINEAR");
    }

    {
        gl_sampler sampler;
        sampler.setup(GL_LINEAR, GL_LINEAR, GL_CLAMP_TO_BORDER);
        sampler.set_border_color(linalg::aliases::float4(1.0f, 1.0f, 1.0f, 1.0f));
        sampler.set_compare(GL_LEQUAL);
        gfx_gate_check(tally, gfx_gate_sampler_parameter(sampler, GL_TEXTURE_MIN_FILTER) == GL_LINEAR && gfx_gate_sampler_parameter(sampler, GL_TEXTURE_MAG_FILTER) == GL_LINEAR, "sampler: LINEAR min and mag");
        gfx_gate_check(tally, gfx_gate_sampler_parameter(sampler, GL_TEXTURE_WRAP_S) == GL_CLAMP_TO_BORDER && gfx_gate_sampler_parameter(sampler, GL_TEXTURE_WRAP_T) == GL_CLAMP_TO_BORDER && gfx_gate_sampler_parameter(sampler, GL_TEXTURE_WRAP_R) == GL_CLAMP_TO_BORDER, "sampler: CLAMP_TO_BORDER on S, T and R");
        std::vector<float> border(4, 0.0f);
        glGetSamplerParameterfv(sampler, GL_TEXTURE_BORDER_COLOR, border.data());
        gfx_gate_check(tally, gfx_gate_all_equal(border, {1.0f}), "sampler: border color (1, 1, 1, 1)");
        gfx_gate_check(tally, gfx_gate_sampler_parameter(sampler, GL_TEXTURE_COMPARE_MODE) == GL_COMPARE_REF_TO_TEXTURE && gfx_gate_sampler_parameter(sampler, GL_TEXTURE_COMPARE_FUNC) == GL_LEQUAL, "sampler: compare REF_TO_TEXTURE, LEQUAL");
    }

    {
        gl_sampler sampler;
        sampler.setup(GL_NEAREST, GL_NEAREST, GL_CLAMP_TO_EDGE);
        gfx_gate_check(tally, gfx_gate_sampler_parameter(sampler, GL_TEXTURE_MIN_FILTER) == GL_NEAREST && gfx_gate_sampler_parameter(sampler, GL_TEXTURE_MAG_FILTER) == GL_NEAREST, "sampler: NEAREST min and mag");
        gfx_gate_check(tally, gfx_gate_sampler_parameter(sampler, GL_TEXTURE_WRAP_S) == GL_CLAMP_TO_EDGE && gfx_gate_sampler_parameter(sampler, GL_TEXTURE_WRAP_T) == GL_CLAMP_TO_EDGE && gfx_gate_sampler_parameter(sampler, GL_TEXTURE_WRAP_R) == GL_CLAMP_TO_EDGE, "sampler: CLAMP_TO_EDGE on S, T and R");
        gfx_gate_check(tally, gfx_gate_sampler_parameter(sampler, GL_TEXTURE_COMPARE_MODE) == GL_NONE, "sampler: no compare without set_compare");
    }
}

// gl_shader_compute's float3, int2 and float4x4 overloads. The shader writes every uniform to a buffer, so all three stay active.
inline void gfx_gate_compute_uniforms(gfx_gate_tally & tally)
{
    const std::string source = R"(#version 450
layout(local_size_x = 1) in;
uniform vec3 u_v3;
uniform ivec2 u_i2;
uniform mat4 u_m4;
layout(std430, binding = 0) buffer gfx_gate_out { vec4 values[6]; };
void main()
{
    values[0] = vec4(u_v3, 0.0);
    values[1] = vec4(vec2(u_i2), 0.0, 0.0);
    for (int c = 0; c < 4; ++c) values[2 + c] = u_m4[c];
}
)";
    try
    {
        gl_shader_compute shader(source);
        const GLint v3_location = shader.get_uniform_location("u_v3");
        const GLint i2_location = shader.get_uniform_location("u_i2");
        const GLint m4_location = shader.get_uniform_location("u_m4");
        gfx_gate_check(tally, v3_location != -1 && i2_location != -1 && m4_location != -1, "compute uniforms: u_v3, u_i2 and u_m4 are active");
        if (v3_location == -1 || i2_location == -1 || m4_location == -1) return;

        const linalg::aliases::float3 v3(0.5f, -1.25f, 3.0f);
        const linalg::aliases::int2 i2(-7, 42);
        linalg::aliases::float4x4 m4;
        for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) m4[c][r] = static_cast<float>(c * 4 + r + 1);   // not symmetric: a transposed upload fails
        shader.uniform("u_v3", v3);
        shader.uniform("u_i2", i2);
        shader.uniform("u_m4", m4);

        std::vector<float> read_v3(3, 0.0f);
        glGetUniformfv(shader.handle(), v3_location, read_v3.data());
        gfx_gate_check(tally, read_v3[0] == v3[0] && read_v3[1] == v3[1] && read_v3[2] == v3[2], "compute uniforms: float3 (0.5, -1.25, 3)");

        std::vector<GLint> read_i2(2, 0);
        glGetUniformiv(shader.handle(), i2_location, read_i2.data());
        gfx_gate_check(tally, read_i2[0] == -7 && read_i2[1] == 42, "compute uniforms: int2 (-7, 42)");

        std::vector<float> read_m4(16, 0.0f);
        glGetUniformfv(shader.handle(), m4_location, read_m4.data());
        bool column_major = true;
        for (int i = 0; i < 16; ++i) if (read_m4[i] != static_cast<float>(i + 1)) column_major = false;
        gfx_gate_check(tally, column_major, "compute uniforms: float4x4 column-major, not transposed");
    }
    catch (const std::exception & e)
    {
        gfx_gate_check(tally, false, std::string("compute uniforms: ") + e.what());
    }
}

inline GLint gfx_gate_attachment_parameter(GLuint framebuffer, GLenum attachment, GLenum name) { GLint value = 0; glGetNamedFramebufferAttachmentParameteriv(framebuffer, attachment, name, &value); return value; }
inline GLint gfx_gate_renderbuffer_parameter(GLuint renderbuffer, GLenum name) { GLint value = 0; glGetNamedRenderbufferParameteriv(renderbuffer, name, &value); return value; }
inline bool gfx_gate_complete(GLuint framebuffer) { return glCheckNamedFramebufferStatus(framebuffer, GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE; }

inline bool gfx_gate_attached(GLuint framebuffer, GLenum attachment, GLenum type, GLuint name)
{
    return gfx_gate_attachment_parameter(framebuffer, attachment, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE) == static_cast<GLint>(type) &&
           gfx_gate_attachment_parameter(framebuffer, attachment, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME) == static_cast<GLint>(name);
}

// A single-sample attachment: an immutable 2D texture with the eye texture's parameters (LINEAR, CLAMP_TO_EDGE, MAX_LEVEL 0)
inline bool gfx_gate_target_texture(GLuint texture)
{
    return gfx_gate_texture_parameter(texture, GL_TEXTURE_TARGET) == GL_TEXTURE_2D && gfx_gate_texture_parameter(texture, GL_TEXTURE_IMMUTABLE_FORMAT) == GL_TRUE &&
           gfx_gate_texture_parameter(texture, GL_TEXTURE_MIN_FILTER) == GL_LINEAR && gfx_gate_texture_parameter(texture, GL_TEXTURE_MAG_FILTER) == GL_LINEAR &&
           gfx_gate_texture_parameter(texture, GL_TEXTURE_WRAP_S) == GL_CLAMP_TO_EDGE && gfx_gate_texture_parameter(texture, GL_TEXTURE_WRAP_T) == GL_CLAMP_TO_EDGE &&
           gfx_gate_texture_parameter(texture, GL_TEXTURE_MAX_LEVEL) == 0;
}

inline bool gfx_gate_texture_size(GLuint texture, GLint width, GLint height)
{
    return gfx_gate_level_parameter(texture, GL_TEXTURE_WIDTH) == width && gfx_gate_level_parameter(texture, GL_TEXTURE_HEIGHT) == height;
}

// Clears and blits obey the write masks and the scissor test
inline void gfx_gate_write_everything()
{
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glDisable(GL_SCISSOR_TEST);
}

inline std::vector<float> gfx_gate_read_color(GLuint texture, GLsizei texels)
{
    std::vector<float> values(static_cast<size_t>(texels) * 4, 0.0f);
    glGetTextureImage(texture, 0, GL_RGBA, GL_FLOAT, static_cast<GLsizei>(values.size() * sizeof(float)), values.data());
    return values;
}

inline std::vector<float> gfx_gate_read_depth(GLuint texture, GLsizei texels)
{
    std::vector<float> values(static_cast<size_t>(texels), 0.0f);
    glGetTextureImage(texture, 0, GL_DEPTH_COMPONENT, GL_FLOAT, static_cast<GLsizei>(values.size() * sizeof(float)), values.data());
    return values;
}

// gl_render_target: ensure, same-argument reuse, resize, multisample renderbuffers, resolve_to, two colours without depth,
// an incomplete target, release and moves; render_view's defaults
inline void gfx_gate_render_targets(gfx_gate_tally & tally)
{
    using linalg::aliases::int2;
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    const std::vector<GLenum> hdr = {GL_RGBA16F};

    {
        polymer::gl_render_target target;
        target.ensure(int2(8, 6), 1, hdr, GL_DEPTH_COMPONENT32F);
        const GLuint framebuffer = target.framebuffer();
        const GLuint color = target.color();
        const GLuint depth = target.depth();
        gfx_gate_check(tally, framebuffer != 0 && gfx_gate_complete(framebuffer), "render target: 8x6 RGBA16F + D32F is complete");
        gfx_gate_check(tally, gfx_gate_attached(framebuffer, GL_COLOR_ATTACHMENT0, GL_TEXTURE, color) && gfx_gate_attached(framebuffer, GL_DEPTH_ATTACHMENT, GL_TEXTURE, depth), "render target: color() and depth() are the attached textures");
        gfx_gate_check(tally, gfx_gate_level_parameter(color, GL_TEXTURE_INTERNAL_FORMAT) == GL_RGBA16F && gfx_gate_level_parameter(depth, GL_TEXTURE_INTERNAL_FORMAT) == GL_DEPTH_COMPONENT32F, "render target: formats RGBA16F and D32F");
        gfx_gate_check(tally, gfx_gate_texture_size(color, 8, 6) && gfx_gate_texture_size(depth, 8, 6), "render target: both attachments 8x6");
        gfx_gate_check(tally, gfx_gate_target_texture(color) && gfx_gate_target_texture(depth), "render target: immutable 2D, LINEAR, CLAMP_TO_EDGE, MAX_LEVEL 0 on both attachments");

        // A recycled name would pass a name comparison alone: the cleared markers must survive too
        gfx_gate_write_everything();
        const std::vector<float> marker = {0.25f, 0.5f, 0.75f, 1.0f};
        const float depth_marker = 0.25f;
        glClearNamedFramebufferfv(framebuffer, GL_COLOR, 0, marker.data());
        glClearNamedFramebufferfv(framebuffer, GL_DEPTH, 0, &depth_marker);
        target.ensure(int2(8, 6), 1, hdr, GL_DEPTH_COMPONENT32F);
        const bool same_names = target.framebuffer() == framebuffer && target.color() == color && target.depth() == depth;
        const bool same_contents = gfx_gate_all_equal(gfx_gate_read_color(target.color(), 8 * 6), marker) && gfx_gate_all_equal(gfx_gate_read_depth(target.depth(), 8 * 6), {depth_marker});
        gfx_gate_check(tally, same_names && same_contents, "render target: the same arguments keep all three names and the cleared markers");

        target.ensure(int2(16, 12), 1, hdr, GL_DEPTH_COMPONENT32F);
        gfx_gate_check(tally, gfx_gate_complete(target.framebuffer()) && gfx_gate_texture_size(target.color(), 16, 12) && gfx_gate_texture_size(target.depth(), 16, 12), "render target: a new size rebuilds at 16x12");

        target.ensure(int2(16, 12), 4, hdr, GL_DEPTH_COMPONENT32F);
        const GLuint multisample = target.framebuffer();
        gfx_gate_check(tally, gfx_gate_attached(multisample, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, target.color()) && gfx_gate_attached(multisample, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, target.depth()), "render target: 4 samples attach renderbuffers");
        const GLint color_samples = gfx_gate_renderbuffer_parameter(target.color(), GL_RENDERBUFFER_SAMPLES);
        const GLint depth_samples = gfx_gate_renderbuffer_parameter(target.depth(), GL_RENDERBUFFER_SAMPLES);
        std::printf("[gfx-gate] info: 4 samples requested, GL_RENDERBUFFER_SAMPLES color %d, depth %d\n", color_samples, depth_samples);
        gfx_gate_check(tally, color_samples >= 4 && depth_samples >= 4, "render target: GL_RENDERBUFFER_SAMPLES >= 4");
        gfx_gate_check(tally, gfx_gate_renderbuffer_parameter(target.color(), GL_RENDERBUFFER_INTERNAL_FORMAT) == GL_RGBA16F && gfx_gate_renderbuffer_parameter(target.depth(), GL_RENDERBUFFER_INTERNAL_FORMAT) == GL_DEPTH_COMPONENT32F &&
                              gfx_gate_renderbuffer_parameter(target.color(), GL_RENDERBUFFER_WIDTH) == 16 && gfx_gate_renderbuffer_parameter(target.color(), GL_RENDERBUFFER_HEIGHT) == 12, "render target: 4 samples, RGBA16F + D32F renderbuffers at 16x12");
        gfx_gate_check(tally, gfx_gate_complete(multisample), "render target: 4 samples is complete");
    }

    {
        polymer::gl_render_target multisample;
        polymer::gl_render_target resolved;
        multisample.ensure(int2(16, 12), 4, hdr, GL_DEPTH_COMPONENT32F);
        resolved.ensure(int2(16, 12), 1, hdr, GL_DEPTH_COMPONENT32F);
        gfx_gate_write_everything();
        const std::vector<float> color = {0.125f, 0.375f, 0.625f, 0.875f};
        const std::vector<float> black(4, 0.0f);
        const float depth = 0.25f;
        const float far_depth = 1.0f;
        glClearNamedFramebufferfv(multisample.framebuffer(), GL_COLOR, 0, color.data());
        glClearNamedFramebufferfv(multisample.framebuffer(), GL_DEPTH, 0, &depth);
        glClearNamedFramebufferfv(resolved.framebuffer(), GL_COLOR, 0, black.data());
        glClearNamedFramebufferfv(resolved.framebuffer(), GL_DEPTH, 0, &far_depth);
        multisample.resolve_to(resolved);
        gfx_gate_check(tally, gfx_gate_all_equal(gfx_gate_read_color(resolved.color(), 16 * 12), color), "resolve_to: every texel is (0.125, 0.375, 0.625, 0.875)");
        gfx_gate_check(tally, gfx_gate_all_equal(gfx_gate_read_depth(resolved.depth(), 16 * 12), {depth}), "resolve_to: every depth texel is 0.25");
    }

    {
        polymer::gl_render_target target;
        target.ensure(int2(8, 6), 1, {GL_RGBA16F, GL_RGBA8}, 0);
        const GLuint framebuffer = target.framebuffer();
        gfx_gate_check(tally, gfx_gate_attached(framebuffer, GL_COLOR_ATTACHMENT0, GL_TEXTURE, target.color(0)) && gfx_gate_attached(framebuffer, GL_COLOR_ATTACHMENT1, GL_TEXTURE, target.color(1)) &&
                              gfx_gate_level_parameter(target.color(0), GL_TEXTURE_INTERNAL_FORMAT) == GL_RGBA16F && gfx_gate_level_parameter(target.color(1), GL_TEXTURE_INTERNAL_FORMAT) == GL_RGBA8, "two colours: RGBA16F and RGBA8 attached at 0 and 1");
        gfx_gate_check(tally, gfx_gate_attachment_parameter(framebuffer, GL_DEPTH_ATTACHMENT, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE) == GL_NONE && target.depth() == 0, "two colours: depth format 0 attaches no depth");
        GLint draw_buffers[3] = {0, 0, 0};
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffer);
        for (int i = 0; i < 3; ++i) glGetIntegerv(static_cast<GLenum>(GL_DRAW_BUFFER0 + i), &draw_buffers[i]);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        gfx_gate_check(tally, draw_buffers[0] == GL_COLOR_ATTACHMENT0 && draw_buffers[1] == GL_COLOR_ATTACHMENT1 && draw_buffers[2] == GL_NONE, "two colours: GL_DRAW_BUFFER0/1 = COLOR_ATTACHMENT0/1, DRAW_BUFFER2 = NONE");
        gfx_gate_check(tally, gfx_gate_complete(framebuffer), "two colours: complete");
    }

    {
        polymer::gl_render_target target;
        bool threw = false;
        try { target.ensure(int2(4, 4), 1, {}, 0); }
        catch (const std::runtime_error &) { threw = true; }
        gfx_gate_check(tally, threw && target.framebuffer() == 0 && target.color() == 0 && target.depth() == 0, "render target: no attachments throws and leaves framebuffer() == 0");
    }

    {
        polymer::gl_render_target target;
        target.ensure(int2(4, 4), 1, hdr, GL_DEPTH_COMPONENT32F);
        const GLuint framebuffer = target.framebuffer();
        const GLuint color = target.color();
        const GLuint depth = target.depth();
        target.release();
        gfx_gate_check(tally, target.framebuffer() == 0 && target.color() == 0 && target.depth() == 0 && target.size() == int2(0, 0) && target.samples() == 0, "release: the accessors return 0");
        gfx_gate_check(tally, !glIsFramebuffer(framebuffer) && !glIsTexture(color) && !glIsTexture(depth), "release: the framebuffer and both textures are deleted");
    }

    {
        polymer::gl_render_target source;
        source.ensure(int2(4, 4), 1, hdr, GL_DEPTH_COMPONENT32F);
        const GLuint framebuffer = source.framebuffer();
        const GLuint color = source.color();
        const GLuint depth = source.depth();

        polymer::gl_render_target moved(std::move(source));
        gfx_gate_check(tally, moved.framebuffer() == framebuffer && moved.color() == color && moved.depth() == depth && source.framebuffer() == 0 && source.color() == 0 && source.depth() == 0, "move construction transfers the names and zeroes the source");

        polymer::gl_render_target assigned;
        assigned = std::move(moved);
        gfx_gate_check(tally, assigned.framebuffer() == framebuffer && assigned.color() == color && assigned.depth() == depth && moved.framebuffer() == 0 && moved.color() == 0 && moved.depth() == 0 && glIsFramebuffer(framebuffer), "move assignment transfers the names and zeroes the source");

        assigned = polymer::gl_render_target();
        gfx_gate_check(tally, assigned.framebuffer() == 0 && !glIsFramebuffer(framebuffer) && !glIsTexture(color) && !glIsTexture(depth), "assigning a default-constructed target deletes the names");
    }

    const polymer::render_view view = polymer::render_view();
    gfx_gate_check(tally, view.view == polymer::Identity4x4 && view.projection == polymer::Identity4x4, "render_view: Identity4x4 view and projection by default");
}

// draw_fullscreen_triangle into an output_target: fullscreen_vert.glsl's text and a constant fragment cover all 16 pixels
inline void gfx_gate_fullscreen_triangle(gfx_gate_tally & tally)
{
    const std::string vertex = R"(#version 450

out vec2 v_texcoord;

void main()
{
    vec2 positions[3] = vec2[3]( vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0) );
    gl_Position = vec4(positions[gl_VertexID], 0.0, 1.0);
    v_texcoord = positions[gl_VertexID] * 0.5 + 0.5;
}
)";
    const std::string fragment = R"(#version 450
layout(location = 0) out vec4 f_color;
void main() { f_color = vec4(0.25, 0.5, 0.75, 1.0); }
)";
    try
    {
        gl_shader shader(vertex, fragment);
        polymer::gl_render_target target;
        target.ensure(linalg::aliases::int2(4, 4), 1, {GL_RGBA8}, 0);
        const polymer::output_target out{target.framebuffer(), linalg::aliases::int4(0, 0, 4, 4)};

        glBindFramebuffer(GL_FRAMEBUFFER, out.framebuffer);
        glViewport(out.rect.x, out.rect.y, out.rect.z, out.rect.w);
        glDisable(GL_CULL_FACE);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_BLEND);
        glDisable(GL_SCISSOR_TEST);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        const std::vector<float> black(4, 0.0f);
        glClearNamedFramebufferfv(out.framebuffer, GL_COLOR, 0, black.data());

        GLuint vao = 0;
        glCreateVertexArrays(1, &vao);
        shader.bind();
        polymer::draw_fullscreen_triangle(vao);
        GLint vao_binding = -1;
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao_binding);
        std::vector<uint8_t> pixels(4 * 4 * 4, 0);
        glReadPixels(0, 0, 4, 4, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        shader.unbind();
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteVertexArrays(1, &vao);

        const int expected[4] = {64, 128, 191, 255};
        bool covered = true;
        for (size_t i = 0; i < pixels.size(); ++i) if (std::abs(static_cast<int>(pixels[i]) - expected[i % 4]) > 1) covered = false;
        gfx_gate_check(tally, covered, "fullscreen triangle: all 16 pixels = (64, 128, 191, 255) +-1");
        gfx_gate_check(tally, vao_binding == 0, "fullscreen triangle: the VAO binding is 0 afterwards");
    }
    catch (const std::exception & e)
    {
        gfx_gate_check(tally, false, std::string("fullscreen triangle: ") + e.what());
    }
}

// The raw GL values apply_raster_state must leave behind
struct gfx_gate_raster_expect
{
    bool cull = false;
    GLint cull_face = GL_BACK;    // read only when cull is on
    bool blend = false;           // when on, SRC_ALPHA / ONE_MINUS_SRC_ALPHA and FUNC_ADD are read too
    bool depth_test = false;
    GLint depth_func = GL_LESS;
    bool depth_write = false;
    GLint polygon_mode = GL_FILL;
    bool offset_fill = false;
    bool offset_line = false;
    float factor = 0.0f;
    float units = 0.0f;
    float line_width = 1.0f;
};

inline void gfx_gate_set_capability(GLenum capability, bool enabled)
{
    if (enabled) glEnable(capability);
    else glDisable(capability);
}

inline GLint gfx_gate_integer(GLenum name) { GLint value = 0; glGetIntegerv(name, &value); return value; }
inline GLfloat gfx_gate_float(GLenum name) { GLfloat value = 0.0f; glGetFloatv(name, &value); return value; }

// Forces the opposite of every expected value, plus front face CW and the scissor test on, then applies s and reads back
inline void gfx_gate_raster_case(gfx_gate_tally & tally, const std::string & name, const polymer::raster_state & s, const gfx_gate_raster_expect & e)
{
    gfx_gate_set_capability(GL_CULL_FACE, !e.cull);
    glCullFace(e.cull_face == GL_FRONT ? GL_BACK : GL_FRONT);
    gfx_gate_set_capability(GL_BLEND, !e.blend);
    glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);
    glBlendEquationSeparate(GL_FUNC_REVERSE_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT);
    gfx_gate_set_capability(GL_DEPTH_TEST, !e.depth_test);
    glDepthFunc(GL_GREATER);
    glDepthMask(e.depth_write ? GL_FALSE : GL_TRUE);
    glPolygonMode(GL_FRONT_AND_BACK, e.polygon_mode == GL_LINE ? GL_FILL : GL_LINE);
    gfx_gate_set_capability(GL_POLYGON_OFFSET_FILL, !e.offset_fill);
    gfx_gate_set_capability(GL_POLYGON_OFFSET_LINE, !e.offset_line);
    glPolygonOffset(-3.0f, -5.0f);
    glLineWidth(e.line_width + 1.0f);
    glFrontFace(GL_CW);
    glEnable(GL_SCISSOR_TEST);

    polymer::apply_raster_state(s);

    GLboolean depth_write = GL_FALSE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_write);
    GLint polygon_mode[2] = {0, 0};
    glGetIntegerv(GL_POLYGON_MODE, polygon_mode);

    gfx_gate_check(tally, (glIsEnabled(GL_CULL_FACE) == GL_TRUE) == e.cull, name + ": GL_CULL_FACE");
    if (e.cull) gfx_gate_check(tally, gfx_gate_integer(GL_CULL_FACE_MODE) == e.cull_face, name + ": GL_CULL_FACE_MODE");
    gfx_gate_check(tally, (glIsEnabled(GL_BLEND) == GL_TRUE) == e.blend, name + ": GL_BLEND");
    if (e.blend)
    {
        gfx_gate_check(tally, gfx_gate_integer(GL_BLEND_SRC_RGB) == GL_SRC_ALPHA && gfx_gate_integer(GL_BLEND_DST_RGB) == GL_ONE_MINUS_SRC_ALPHA &&
                              gfx_gate_integer(GL_BLEND_SRC_ALPHA) == GL_SRC_ALPHA && gfx_gate_integer(GL_BLEND_DST_ALPHA) == GL_ONE_MINUS_SRC_ALPHA, name + ": blend func SRC_ALPHA, ONE_MINUS_SRC_ALPHA");
        gfx_gate_check(tally, gfx_gate_integer(GL_BLEND_EQUATION_RGB) == GL_FUNC_ADD && gfx_gate_integer(GL_BLEND_EQUATION_ALPHA) == GL_FUNC_ADD, name + ": blend equations FUNC_ADD");
    }
    gfx_gate_check(tally, (glIsEnabled(GL_DEPTH_TEST) == GL_TRUE) == e.depth_test, name + ": GL_DEPTH_TEST");
    gfx_gate_check(tally, gfx_gate_integer(GL_DEPTH_FUNC) == e.depth_func, name + ": GL_DEPTH_FUNC");
    gfx_gate_check(tally, (depth_write == GL_TRUE) == e.depth_write, name + ": GL_DEPTH_WRITEMASK");
    gfx_gate_check(tally, polygon_mode[0] == e.polygon_mode, name + ": GL_POLYGON_MODE");
    gfx_gate_check(tally, (glIsEnabled(GL_POLYGON_OFFSET_FILL) == GL_TRUE) == e.offset_fill, name + ": GL_POLYGON_OFFSET_FILL");
    gfx_gate_check(tally, (glIsEnabled(GL_POLYGON_OFFSET_LINE) == GL_TRUE) == e.offset_line, name + ": GL_POLYGON_OFFSET_LINE");
    gfx_gate_check(tally, gfx_gate_float(GL_POLYGON_OFFSET_FACTOR) == e.factor && gfx_gate_float(GL_POLYGON_OFFSET_UNITS) == e.units, name + ": polygon offset factor and units");
    gfx_gate_check(tally, gfx_gate_float(GL_LINE_WIDTH) == e.line_width, name + ": GL_LINE_WIDTH");
    gfx_gate_check(tally, gfx_gate_integer(GL_FRONT_FACE) == GL_CW, name + ": front face CW unchanged");
    gfx_gate_check(tally, glIsEnabled(GL_SCISSOR_TEST) == GL_TRUE, name + ": scissor test on unchanged");
}

// apply_raster_state: the default state, then two states that differ from it (and from each other) in every field
inline void gfx_gate_raster_state(gfx_gate_tally & tally)
{
    {
        gfx_gate_raster_expect e;
        e.cull = true;
        e.cull_face = GL_BACK;
        e.depth_test = true;
        e.depth_func = GL_LESS;
        e.depth_write = true;
        gfx_gate_raster_case(tally, "raster default", polymer::raster_state(), e);
    }
    {
        polymer::raster_state s;
        s.cull = polymer::cull_mode::front;
        s.blend = polymer::blend_mode::alpha;
        s.depth_func = polymer::depth_compare::lequal;
        s.depth_test = false;
        s.depth_write = false;
        s.wireframe = true;
        s.line_width = 3.0f;
        s.polygon_offset = linalg::aliases::float2(1.5f, 2.0f);
        gfx_gate_raster_expect e;
        e.cull = true;
        e.cull_face = GL_FRONT;
        e.blend = true;
        e.depth_func = GL_LEQUAL;
        e.polygon_mode = GL_LINE;
        e.offset_fill = true;
        e.offset_line = true;
        e.factor = 1.5f;
        e.units = 2.0f;
        e.line_width = 3.0f;
        gfx_gate_raster_case(tally, "raster front/alpha/lequal/wireframe", s, e);
    }
    {
        polymer::raster_state s;
        s.cull = polymer::cull_mode::none;
        s.depth_func = polymer::depth_compare::always;
        s.polygon_offset = linalg::aliases::float2(2.5f, 0.0f);
        gfx_gate_raster_expect e;
        e.depth_test = true;
        e.depth_func = GL_ALWAYS;
        e.depth_write = true;
        e.offset_fill = true;
        e.factor = 2.5f;
        gfx_gate_raster_case(tally, "raster none/always/offset fill", s, e);
    }
}

// The §5.4 state the gate sets with raw GL calls and reads back with raw glGet* calls. The gate keeps GL_TEXTURE5 active
// throughout, so a snapshot that read or bound the active unit instead of unit 0 would show.
struct gfx_gate_snapshot_state
{
    GLint draw_framebuffer = 0;
    GLint read_framebuffer = 0;
    std::array<GLint, 4> viewport = {0, 0, 0, 0};
    std::array<GLint, 4> scissor_box = {0, 0, 0, 0};
    bool scissor_test = false;
    bool depth_test = false;
    GLint depth_func = GL_LESS;
    bool depth_write = true;
    bool blend = false;
    std::array<GLint, 4> blend_func = {GL_ONE, GL_ZERO, GL_ONE, GL_ZERO};    // src rgb, dst rgb, src alpha, dst alpha
    std::array<GLint, 2> blend_equation = {GL_FUNC_ADD, GL_FUNC_ADD};       // rgb, alpha
    bool cull = false;
    GLint cull_face = GL_BACK;
    GLint front_face = GL_CCW;
    GLint polygon_mode = GL_FILL;
    bool offset_fill = false;
    bool offset_line = false;
    float factor = 0.0f;
    float units = 0.0f;
    float line_width = 1.0f;
    bool framebuffer_srgb = false;
    bool multisample = true;
    bool program_point_size = false;
    bool stencil_test = false;
    std::array<GLboolean, 4> color_mask = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
    GLint program = 0;
    GLint vertex_array = 0;
    GLint pack_buffer = 0;
    GLint unit0_texture = 0;
};

inline void gfx_gate_set_snapshot_state(const gfx_gate_snapshot_state & s)
{
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s.draw_framebuffer);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, s.read_framebuffer);
    glViewport(s.viewport[0], s.viewport[1], s.viewport[2], s.viewport[3]);
    glScissor(s.scissor_box[0], s.scissor_box[1], s.scissor_box[2], s.scissor_box[3]);
    gfx_gate_set_capability(GL_SCISSOR_TEST, s.scissor_test);
    gfx_gate_set_capability(GL_DEPTH_TEST, s.depth_test);
    glDepthFunc(s.depth_func);
    glDepthMask(s.depth_write ? GL_TRUE : GL_FALSE);
    gfx_gate_set_capability(GL_BLEND, s.blend);
    glBlendFuncSeparate(s.blend_func[0], s.blend_func[1], s.blend_func[2], s.blend_func[3]);
    glBlendEquationSeparate(s.blend_equation[0], s.blend_equation[1]);
    gfx_gate_set_capability(GL_CULL_FACE, s.cull);
    glCullFace(s.cull_face);
    glFrontFace(s.front_face);
    glPolygonMode(GL_FRONT_AND_BACK, s.polygon_mode);
    gfx_gate_set_capability(GL_POLYGON_OFFSET_FILL, s.offset_fill);
    gfx_gate_set_capability(GL_POLYGON_OFFSET_LINE, s.offset_line);
    glPolygonOffset(s.factor, s.units);
    glLineWidth(s.line_width);
    gfx_gate_set_capability(GL_FRAMEBUFFER_SRGB, s.framebuffer_srgb);
    gfx_gate_set_capability(GL_MULTISAMPLE, s.multisample);
    gfx_gate_set_capability(GL_PROGRAM_POINT_SIZE, s.program_point_size);
    gfx_gate_set_capability(GL_STENCIL_TEST, s.stencil_test);
    glColorMask(s.color_mask[0], s.color_mask[1], s.color_mask[2], s.color_mask[3]);
    glUseProgram(s.program);
    glBindVertexArray(s.vertex_array);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, s.pack_buffer);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s.unit0_texture);
    glActiveTexture(GL_TEXTURE5);
}

// GL_ACTIVE_TEXTURE first (still GL_TEXTURE5), then every field; unit 0 is read through the selector, which is left at 5
inline void gfx_gate_snapshot_matches(gfx_gate_tally & tally, const std::string & name, const gfx_gate_snapshot_state & e)
{
    gfx_gate_check(tally, gfx_gate_integer(GL_ACTIVE_TEXTURE) == GL_TEXTURE5, name + ": GL_ACTIVE_TEXTURE still GL_TEXTURE5");

    std::array<GLint, 4> viewport = {0, 0, 0, 0};
    std::array<GLint, 4> scissor_box = {0, 0, 0, 0};
    glGetIntegerv(GL_VIEWPORT, viewport.data());
    glGetIntegerv(GL_SCISSOR_BOX, scissor_box.data());
    GLboolean depth_write = GL_FALSE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_write);
    GLint polygon_mode[2] = {0, 0};
    glGetIntegerv(GL_POLYGON_MODE, polygon_mode);
    std::array<GLboolean, 4> color_mask = {GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE};
    glGetBooleanv(GL_COLOR_WRITEMASK, color_mask.data());
    const std::array<GLint, 4> blend_func = {gfx_gate_integer(GL_BLEND_SRC_RGB), gfx_gate_integer(GL_BLEND_DST_RGB), gfx_gate_integer(GL_BLEND_SRC_ALPHA), gfx_gate_integer(GL_BLEND_DST_ALPHA)};
    const std::array<GLint, 2> blend_equation = {gfx_gate_integer(GL_BLEND_EQUATION_RGB), gfx_gate_integer(GL_BLEND_EQUATION_ALPHA)};
    glActiveTexture(GL_TEXTURE0);
    const GLint unit0_texture = gfx_gate_integer(GL_TEXTURE_BINDING_2D);
    glActiveTexture(GL_TEXTURE5);

    gfx_gate_check(tally, gfx_gate_integer(GL_DRAW_FRAMEBUFFER_BINDING) == e.draw_framebuffer, name + ": GL_DRAW_FRAMEBUFFER_BINDING");
    gfx_gate_check(tally, gfx_gate_integer(GL_READ_FRAMEBUFFER_BINDING) == e.read_framebuffer, name + ": GL_READ_FRAMEBUFFER_BINDING");
    gfx_gate_check(tally, viewport == e.viewport, name + ": GL_VIEWPORT");
    gfx_gate_check(tally, scissor_box == e.scissor_box, name + ": GL_SCISSOR_BOX");
    gfx_gate_check(tally, (glIsEnabled(GL_SCISSOR_TEST) == GL_TRUE) == e.scissor_test, name + ": GL_SCISSOR_TEST");
    gfx_gate_check(tally, (glIsEnabled(GL_DEPTH_TEST) == GL_TRUE) == e.depth_test, name + ": GL_DEPTH_TEST");
    gfx_gate_check(tally, gfx_gate_integer(GL_DEPTH_FUNC) == e.depth_func, name + ": GL_DEPTH_FUNC");
    gfx_gate_check(tally, (depth_write == GL_TRUE) == e.depth_write, name + ": GL_DEPTH_WRITEMASK");
    gfx_gate_check(tally, (glIsEnabled(GL_BLEND) == GL_TRUE) == e.blend, name + ": GL_BLEND");
    gfx_gate_check(tally, blend_func == e.blend_func, name + ": blend func separate");
    gfx_gate_check(tally, blend_equation == e.blend_equation, name + ": blend equation separate");
    gfx_gate_check(tally, (glIsEnabled(GL_CULL_FACE) == GL_TRUE) == e.cull, name + ": GL_CULL_FACE");
    gfx_gate_check(tally, gfx_gate_integer(GL_CULL_FACE_MODE) == e.cull_face, name + ": GL_CULL_FACE_MODE");
    gfx_gate_check(tally, gfx_gate_integer(GL_FRONT_FACE) == e.front_face, name + ": GL_FRONT_FACE");
    gfx_gate_check(tally, polygon_mode[0] == e.polygon_mode, name + ": GL_POLYGON_MODE");
    gfx_gate_check(tally, (glIsEnabled(GL_POLYGON_OFFSET_FILL) == GL_TRUE) == e.offset_fill, name + ": GL_POLYGON_OFFSET_FILL");
    gfx_gate_check(tally, (glIsEnabled(GL_POLYGON_OFFSET_LINE) == GL_TRUE) == e.offset_line, name + ": GL_POLYGON_OFFSET_LINE");
    gfx_gate_check(tally, gfx_gate_float(GL_POLYGON_OFFSET_FACTOR) == e.factor && gfx_gate_float(GL_POLYGON_OFFSET_UNITS) == e.units, name + ": polygon offset factor and units");
    gfx_gate_check(tally, gfx_gate_float(GL_LINE_WIDTH) == e.line_width, name + ": GL_LINE_WIDTH");
    gfx_gate_check(tally, (glIsEnabled(GL_FRAMEBUFFER_SRGB) == GL_TRUE) == e.framebuffer_srgb, name + ": GL_FRAMEBUFFER_SRGB");
    gfx_gate_check(tally, (glIsEnabled(GL_MULTISAMPLE) == GL_TRUE) == e.multisample, name + ": GL_MULTISAMPLE");
    gfx_gate_check(tally, (glIsEnabled(GL_PROGRAM_POINT_SIZE) == GL_TRUE) == e.program_point_size, name + ": GL_PROGRAM_POINT_SIZE");
    gfx_gate_check(tally, (glIsEnabled(GL_STENCIL_TEST) == GL_TRUE) == e.stencil_test, name + ": GL_STENCIL_TEST");
    gfx_gate_check(tally, color_mask == e.color_mask, name + ": GL_COLOR_WRITEMASK");
    gfx_gate_check(tally, gfx_gate_integer(GL_CURRENT_PROGRAM) == e.program, name + ": GL_CURRENT_PROGRAM");
    gfx_gate_check(tally, gfx_gate_integer(GL_VERTEX_ARRAY_BINDING) == e.vertex_array, name + ": GL_VERTEX_ARRAY_BINDING");
    gfx_gate_check(tally, gfx_gate_integer(GL_PIXEL_PACK_BUFFER_BINDING) == e.pack_buffer, name + ": GL_PIXEL_PACK_BUFFER_BINDING");
    gfx_gate_check(tally, unit0_texture == e.unit0_texture, name + ": unit 0 GL_TEXTURE_BINDING_2D");
}

// capture_gl_state / restore_gl_state between two states that differ in every §5.4 field (PC4's adversarial entry state)
inline void gfx_gate_state_snapshot(gfx_gate_tally & tally)
{
    const std::string vertex = R"(#version 450
void main() { gl_Position = vec4(0.0, 0.0, 0.0, 1.0); }
)";
    const std::string fragment = R"(#version 450
layout(location = 0) out vec4 f_color;
void main() { f_color = vec4(1.0); }
)";
    try
    {
        gl_shader shader(vertex, fragment);
        GLuint framebuffers[2] = {0, 0};
        glCreateFramebuffers(2, framebuffers);
        GLuint vertex_array = 0;
        glCreateVertexArrays(1, &vertex_array);
        GLuint pack_buffer = 0;
        glCreateBuffers(1, &pack_buffer);
        GLuint texture = 0;
        glCreateTextures(GL_TEXTURE_2D, 1, &texture);
        GLuint sampler = 0;
        glCreateSamplers(1, &sampler);

        gfx_gate_snapshot_state a;
        a.draw_framebuffer = framebuffers[0];
        a.read_framebuffer = framebuffers[1];
        a.viewport = {3, 5, 17, 19};
        a.scissor_box = {1, 2, 7, 9};
        a.scissor_test = true;
        a.depth_test = true;
        a.depth_func = GL_GEQUAL;
        a.depth_write = false;
        a.blend = true;
        a.blend_func = {GL_SRC_COLOR, GL_DST_COLOR, GL_ONE, GL_ZERO};
        a.blend_equation = {GL_FUNC_SUBTRACT, GL_MAX};
        a.cull = true;
        a.cull_face = GL_FRONT;
        a.front_face = GL_CW;
        a.polygon_mode = GL_LINE;
        a.offset_fill = true;
        a.offset_line = true;
        a.factor = 1.5f;
        a.units = 2.5f;
        a.line_width = 3.0f;
        a.framebuffer_srgb = true;
        a.multisample = false;
        a.program_point_size = true;
        a.stencil_test = true;
        a.color_mask = {GL_TRUE, GL_FALSE, GL_TRUE, GL_FALSE};
        a.program = shader.handle();
        a.vertex_array = vertex_array;
        a.pack_buffer = pack_buffer;
        a.unit0_texture = texture;

        gfx_gate_snapshot_state b;
        b.viewport = {2, 4, 23, 29};
        b.scissor_box = {6, 8, 11, 13};
        b.depth_func = GL_NOTEQUAL;
        b.blend_func = {GL_ONE_MINUS_SRC_COLOR, GL_ONE_MINUS_DST_COLOR, GL_SRC_ALPHA, GL_CONSTANT_COLOR};
        b.blend_equation = {GL_MIN, GL_FUNC_REVERSE_SUBTRACT};
        b.cull_face = GL_BACK;
        b.front_face = GL_CCW;
        b.factor = -0.5f;
        b.units = 4.0f;
        b.line_width = 2.0f;
        b.color_mask = {GL_FALSE, GL_TRUE, GL_FALSE, GL_TRUE};

        gfx_gate_set_snapshot_state(a);
        const polymer::gl_state_snapshot entry_a = polymer::capture_gl_state();
        gfx_gate_snapshot_matches(tally, "snapshot capture A changes nothing", a);

        gfx_gate_set_snapshot_state(b);
        const GLuint sampled_units[5] = {0, 1, 16, 22, 23};
        for (GLuint unit : sampled_units) glBindSampler(unit, sampler);
        polymer::restore_gl_state(entry_a, 23);
        gfx_gate_snapshot_matches(tally, "snapshot restore A over B", a);
        bool samplers_zero = true;
        for (GLuint unit = 0; unit < 23; ++unit)
        {
            glActiveTexture(GL_TEXTURE0 + unit);
            if (gfx_gate_integer(GL_SAMPLER_BINDING) != 0) samplers_zero = false;
        }
        glActiveTexture(GL_TEXTURE0 + 23);
        const GLint sampler_23 = gfx_gate_integer(GL_SAMPLER_BINDING);
        glActiveTexture(GL_TEXTURE5);
        gfx_gate_check(tally, samplers_zero, "snapshot restore A over B: sampler 0 on units 0..22");
        gfx_gate_check(tally, sampler_23 == static_cast<GLint>(sampler), "snapshot restore A over B: unit 23 keeps its sampler");

        gfx_gate_set_snapshot_state(b);
        const polymer::gl_state_snapshot entry_b = polymer::capture_gl_state();
        gfx_gate_set_snapshot_state(a);
        polymer::restore_gl_state(entry_b, 23);
        gfx_gate_snapshot_matches(tally, "snapshot restore B over A", b);

        gfx_gate_set_snapshot_state(gfx_gate_snapshot_state());
        glBindSampler(23, 0);
        glActiveTexture(GL_TEXTURE0);
        glDeleteSamplers(1, &sampler);
        glDeleteTextures(1, &texture);
        glDeleteBuffers(1, &pack_buffer);
        glDeleteVertexArrays(1, &vertex_array);
        glDeleteFramebuffers(2, framebuffers);
    }
    catch (const std::exception & e)
    {
        gfx_gate_check(tally, false, std::string("state snapshot: ") + e.what());
    }
}

inline bool run_gfx_gate()
{
    gfx_gate_tally tally;
    gfx_gate_textures(tally);
    gfx_gate_compute_uniforms(tally);
    gfx_gate_render_targets(tally);
    gfx_gate_fullscreen_triangle(tally);
    gfx_gate_raster_state(tally);
    gfx_gate_state_snapshot(tally);
    std::printf("[gfx-gate] %u passed, %u failed\n", tally.passed, tally.failed);
    std::fflush(stdout);
    return tally.failed == 0;
}

#endif // end polymer_editor_gfx_gate_hpp
