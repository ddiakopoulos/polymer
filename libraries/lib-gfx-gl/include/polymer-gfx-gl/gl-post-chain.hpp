#pragma once

#ifndef polymer_gl_post_chain_hpp
#define polymer_gl_post_chain_hpp

#include "polymer-gfx-gl/gl-api.hpp"
#include "polymer-gfx-gl/gl-render-state.hpp"
#include "polymer-gfx-gl/gl-render-target.hpp"
#include "polymer-gfx-gl/gl-shader-assembly.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

// post_chain: HDR passes, the output transform, display passes, then the present (RENDERER_REVIEW.md §5.3 step 9, §7.4).
// - run() takes a linear HDR texture at size. HDR passes ping-pong through RGBA16F targets; the output transform
//   (post/output_transform_frag.glsl over lib/tonemap.glsl: exposure, operator, exact sRGB OETF, PCG dither) writes an
//   RGBA8 display target at size; display passes ping-pong through RGBA8; the present draws the last display texture
//   into out.rect of out.framebuffer with a full-screen triangle, texel for texel when size equals the rect and
//   bilinear when it is a multiple (supersampling). Nothing is cleared.
// - passthrough accepts display-referred input. Other operators encode sRGB when display_transform::encode_srgb is set.
// - Targets exist only while the enabled passes need them: an RGBA16F ping per HDR pass up to two, one extra RGBA8
//   ping with any display pass. The returned display texture is valid until the next run() or release_targets().
// - GL state: run() snapshots the caller's state and restores it on exit (gl_state_snapshot, §5.4), then binds sampler
//   0 on units 0-15. Before each pass and draw it binds the target and viewport and a full-screen raster: no cull,
//   depth, blend or scissor, full colour mask; sRGB writes and the stencil test are off inside run().
// - One chain per GL context: it owns the VAO for draw_fullscreen_triangle (RA13). Programs compile on the first run().

namespace polymer
{
    // Every operator a UI exposes stays (decision 17). The order is lib/tonemap.glsl's TONEMAP_* constants
    enum class tonemap_operator : uint32_t { passthrough, linear, reinhard, aces_narkowicz, aces_hill, filmic, hejl, agx };

    // UI labels, in enum order. "Hejl" is lib/tonemap.glsl's Hable-form curve of that name
    inline std::array<const char *, 8> tonemap_operator_names()
    {
        return {{"Passthrough", "Linear", "Reinhard", "ACES (Narkowicz)", "ACES (Hill)", "Filmic", "Hejl", "AgX"}};
    }

    struct display_transform
    {
        tonemap_operator op = tonemap_operator::agx;
        float exposure_ev = 0.f;
        float2 agx_grade = {1.f, 1.f};      // (power, saturation) inside AgX, before the outset; sand_dunes: (1.22, 1.25)
        bool dither = true;                 // +-0.5/255 after the OETF; passthrough looks set it false
        bool encode_srgb = true;            // set false to match a display that presents curve values directly
    };

    struct post_context
    {
        GLuint input = 0;                   // RGBA16F linear (HDR pass) or RGBA8 display-encoded (display pass), at size
        GLuint output_framebuffer = 0;      // the chain's target of the same kind and size
        int2 size = {0, 0};
        float time = 0.f;                   // from the caller, so lab runs can freeze it
    };

    // render() reads ctx.input and writes every pixel of ctx.output_framebuffer. The chain has bound that framebuffer, its
    // viewport and the full-screen raster; a pass may draw into targets of its own first. It never binds FB0 and never
    // clears outside its own targets.
    struct post_pass
    {
        bool enabled = true;
        virtual ~post_pass() = default;
        virtual void render(const post_context & ctx) = 0;
    };

    inline gl_shader compile_post_program(const std::string & label, const std::string & vertex_path, const std::string & fragment_path, const std::string & include_dir)
    {
        try
        {
            return gl_shader(assemble_shader_source({vertex_path}, {include_dir}, {}).text, assemble_shader_source({fragment_path}, {include_dir}, {}).text);
        }
        catch (const std::exception & e)
        {
            throw std::runtime_error("post_chain: " + label + ": " + e.what());
        }
    }

    inline void bind_post_target(GLuint framebuffer, const int4 & rect)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glViewport(rect.x, rect.y, rect.z, rect.w);
        glDisable(GL_SCISSOR_TEST);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        raster_state fullscreen;
        fullscreen.cull = cull_mode::none;
        fullscreen.depth_test = false;
        fullscreen.depth_write = false;
        apply_raster_state(fullscreen);
    }

    inline uint32_t count_enabled_passes(const std::vector<std::shared_ptr<post_pass>> & passes)
    {
        uint32_t count = 0;
        for (const std::shared_ptr<post_pass> & pass : passes) if (pass->enabled) ++count;
        return count;
    }

    // Runs the enabled passes in order, each reading the previous output; the k-th enabled pass, counted from first,
    // writes pings[k % 2]. Returns the last output, or input when no pass is enabled.
    inline GLuint run_post_passes(const std::vector<std::shared_ptr<post_pass>> & passes, GLuint input, const int2 & size, float time, std::array<gl_render_target, 2> & pings, uint32_t first, GLenum format)
    {
        GLuint current = input;
        uint32_t k = first;
        for (const std::shared_ptr<post_pass> & pass : passes)
        {
            if (!pass->enabled) continue;
            gl_render_target & target = pings[k % 2];
            target.ensure(size, 1, {format}, 0);
            bind_post_target(target.framebuffer(), int4(0, 0, size.x, size.y));
            post_context ctx;
            ctx.input = current;
            ctx.output_framebuffer = target.framebuffer();
            ctx.size = size;
            ctx.time = time;
            pass->render(ctx);
            current = target.color();
            ++k;
        }
        return current;
    }

    class post_chain
    {
        std::string asset_dir;

        // Invariant: initialized <=> both programs exist
        bool initialized = false;
        gl_shader output_transform_program;
        gl_shader present_program;
        gl_vertex_array_object vao;

        std::array<gl_render_target, 2> hdr_pings;      // RGBA16F
        std::array<gl_render_target, 2> display_pings;  // RGBA8; [0] is the output transform's target

    public:

        explicit post_chain(const std::string & polymer_asset_dir) : asset_dir(polymer_asset_dir) {}   // makes no GL calls

        GLuint run(GLuint input, const int2 & size, float time, const display_transform & transform, const std::vector<std::shared_ptr<post_pass>> & hdr_passes, const std::vector<std::shared_ptr<post_pass>> & display_passes, const output_target & out)
        {
            if (size.x <= 0 || size.y <= 0 || out.rect.z <= 0 || out.rect.w <= 0) throw std::invalid_argument("post_chain: empty size or output rect");

            const gl_state_snapshot entry = capture_gl_state();
            if (!initialized)
            {
                const std::string shaders = asset_dir + "/shaders";
                output_transform_program = compile_post_program("output transform", shaders + "/fullscreen_vert.glsl", shaders + "/post/output_transform_frag.glsl", shaders);
                present_program = compile_post_program("present", shaders + "/fullscreen_vert.glsl", shaders + "/post/present_frag.glsl", shaders);
                initialized = true;
            }
            glBindSamplers(0, 16, nullptr);
            glDisable(GL_FRAMEBUFFER_SRGB);
            glDisable(GL_STENCIL_TEST);

            const uint32_t hdr_count = count_enabled_passes(hdr_passes);
            if (hdr_count < 1) hdr_pings[0].release();
            if (hdr_count < 2) hdr_pings[1].release();
            if (count_enabled_passes(display_passes) < 1) display_pings[1].release();

            const GLuint hdr = run_post_passes(hdr_passes, input, size, time, hdr_pings, 0, GL_RGBA16F);

            display_pings[0].ensure(size, 1, {GL_RGBA8}, 0);
            bind_post_target(display_pings[0].framebuffer(), int4(0, 0, size.x, size.y));
            output_transform_program.bind();
            output_transform_program.texture("s_hdr", 0, hdr, GL_TEXTURE_2D);
            output_transform_program.uniform("u_operator", static_cast<int>(transform.op));
            output_transform_program.uniform("u_exposure", std::exp2(transform.exposure_ev));
            output_transform_program.uniform("u_agx_grade", transform.agx_grade);
            output_transform_program.uniform("u_dither", transform.dither ? 1 : 0);
            output_transform_program.uniform("u_skip_srgb", transform.encode_srgb ? 0 : 1);
            draw_fullscreen_triangle(vao);

            const GLuint display = run_post_passes(display_passes, display_pings[0].color(), size, time, display_pings, 1, GL_RGBA8);

            const int2 rect_size = int2(out.rect.z, out.rect.w);
            bind_post_target(out.framebuffer, out.rect);
            present_program.bind();
            present_program.texture("s_display", 0, display, GL_TEXTURE_2D);
            present_program.uniform("u_origin", float2(static_cast<float>(out.rect.x), static_cast<float>(out.rect.y)));
            present_program.uniform("u_filtered", size != rect_size ? 1 : 0);
            draw_fullscreen_triangle(vao);

            restore_gl_state(entry, 16);
            return display;
        }

        void release_targets()
        {
            for (gl_render_target & target : hdr_pings) target.release();
            for (gl_render_target & target : display_pings) target.release();
        }
    };

} // end namespace polymer

#endif // end polymer_gl_post_chain_hpp
