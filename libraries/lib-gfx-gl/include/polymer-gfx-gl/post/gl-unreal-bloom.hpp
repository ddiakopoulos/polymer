// Adapted from three.js UnrealBloomPass (https://github.com/mrdoob/three.js)
// MIT License, Copyright © 2010-2026 three.js authors. See COPYING.

#pragma once

#ifndef polymer_gl_unreal_bloom_hpp
#define polymer_gl_unreal_bloom_hpp

#include "polymer-gfx-gl/gl-post-chain.hpp"
#include "polymer-core/util/file-io.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

// gl_unreal_bloom: an HDR post pass (post_chain). A soft-threshold bright pass at half size, then a separable Gaussian on
// five mips, each half the previous; the composite writes input + strength * bloom into the chain's output. The mips
// are its own targets, rebuilt when the input size changes. The chain's output transform tonemaps.

inline std::vector<float> compute_gaussian_weights(int32_t kernel_radius)
{
    std::vector<float> weights(kernel_radius + 1);
    float sigma = static_cast<float>(kernel_radius) / 3.0f;
    for (int32_t i = 0; i <= kernel_radius; ++i)
        weights[i] = 0.39894228f * std::exp(-0.5f * i * i / (sigma * sigma)) / sigma;
    return weights;
}

inline int32_t bloom_kernel_radius(int32_t mip) { return 3 + mip * 2; }

struct gl_unreal_bloom_config
{
    float threshold = 0.8f;
    float knee = 0.5f;
    float strength = 1.0f;
    float radius = 0.5f;
};

struct gl_unreal_bloom : public polymer::post_pass
{
    gl_unreal_bloom_config config;

    gl_shader brightness_shader;
    gl_shader blur_shader;
    gl_shader composite_shader;
    gl_vertex_array_object fullscreen_vao;

    std::array<polymer::gl_render_target, 5> mips_h;
    std::array<polymer::gl_render_target, 5> mips_v;
    std::array<std::vector<float>, 5> weights;
    linalg::aliases::int2 input_size = {0, 0};

    gl_unreal_bloom(const std::string & asset_base_path)
    {
        std::string fullscreen_vert = polymer::read_file_text(asset_base_path + "/shaders/fullscreen_vert.glsl");
        std::string bloom_base = asset_base_path + "/shaders/bloom/";

        brightness_shader = gl_shader(fullscreen_vert, polymer::read_file_text(bloom_base + "bloom_brightness_frag.glsl"));
        blur_shader = gl_shader(fullscreen_vert, polymer::read_file_text(bloom_base + "bloom_blur_frag.glsl"));
        composite_shader = gl_shader(fullscreen_vert, polymer::read_file_text(bloom_base + "bloom_composite_frag.glsl"));

        for (int32_t i = 0; i < 5; ++i) weights[i] = compute_gaussian_weights(bloom_kernel_radius(i));
    }

    void render(const polymer::post_context & ctx) override
    {
        if (ctx.size != input_size)
        {
            linalg::aliases::int2 mip = {std::max(1, ctx.size.x / 2), std::max(1, ctx.size.y / 2)};
            for (int32_t i = 0; i < 5; ++i)
            {
                mips_h[i].ensure(mip, 1, {GL_RGBA16F}, 0);
                mips_v[i].ensure(mip, 1, {GL_RGBA16F}, 0);
                mip = {std::max(1, mip.x / 2), std::max(1, mip.y / 2)};
            }
            input_size = ctx.size;
        }

        const linalg::aliases::int2 half = mips_v[0].size();
        glBindFramebuffer(GL_FRAMEBUFFER, mips_v[0].framebuffer());
        glViewport(0, 0, half.x, half.y);
        brightness_shader.bind();
        brightness_shader.texture("s_hdr_color", 0, ctx.input, GL_TEXTURE_2D);
        brightness_shader.uniform("u_threshold", config.threshold);
        brightness_shader.uniform("u_knee", config.knee);
        polymer::draw_fullscreen_triangle(fullscreen_vao);

        for (int32_t i = 0; i < 5; ++i)
        {
            const linalg::aliases::int2 size = mips_v[i].size();
            const int32_t kernel_radius = bloom_kernel_radius(i);
            const GLuint blur_input = mips_v[std::max(0, i - 1)].color();

            blur_shader.bind();
            blur_shader.uniform("u_kernel_radius", kernel_radius);
            blur_shader.uniform("u_weights", kernel_radius + 1, weights[i]);

            glBindFramebuffer(GL_FRAMEBUFFER, mips_h[i].framebuffer());
            glViewport(0, 0, size.x, size.y);
            blur_shader.texture("s_source", 0, blur_input, GL_TEXTURE_2D);
            blur_shader.uniform("u_direction", linalg::aliases::float2(1.0f / static_cast<float>(size.x), 0.0f));
            polymer::draw_fullscreen_triangle(fullscreen_vao);

            glBindFramebuffer(GL_FRAMEBUFFER, mips_v[i].framebuffer());
            blur_shader.texture("s_source", 0, mips_h[i].color(), GL_TEXTURE_2D);
            blur_shader.uniform("u_direction", linalg::aliases::float2(0.0f, 1.0f / static_cast<float>(size.y)));
            polymer::draw_fullscreen_triangle(fullscreen_vao);
        }

        glBindFramebuffer(GL_FRAMEBUFFER, ctx.output_framebuffer);
        glViewport(0, 0, ctx.size.x, ctx.size.y);
        composite_shader.bind();
        composite_shader.texture("s_hdr_color", 0, ctx.input, GL_TEXTURE_2D);
        for (int32_t i = 0; i < 5; ++i) composite_shader.texture(("s_bloom_" + std::to_string(i)).c_str(), 1 + i, mips_v[i].color(), GL_TEXTURE_2D);
        composite_shader.uniform("u_bloom_strength", config.strength);
        composite_shader.uniform("u_bloom_radius", config.radius);
        polymer::draw_fullscreen_triangle(fullscreen_vao);
    }
};

#endif // polymer_gl_unreal_bloom_hpp
