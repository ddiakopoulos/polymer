#pragma once

#ifndef polymer_editor_gfx_gate_hpp
#define polymer_editor_gfx_gate_hpp

#include "polymer-gfx-gl/gl-api.hpp"

#include <cstdio>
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

inline bool run_gfx_gate()
{
    gfx_gate_tally tally;
    gfx_gate_textures(tally);
    gfx_gate_compute_uniforms(tally);
    std::printf("[gfx-gate] %u passed, %u failed\n", tally.passed, tally.failed);
    std::fflush(stdout);
    return tally.failed == 0;
}

#endif // end polymer_editor_gfx_gate_hpp
