#pragma once

#ifndef polymer_renderer_pbr_hpp
#define polymer_renderer_pbr_hpp

#include "polymer-core/math/math-core.hpp"
#include "polymer-core/util/simple-timer.hpp"

#include "polymer-gfx-gl/gl-api.hpp"
#include "polymer-gfx-gl/gl-gpu-timestamps.hpp"
#include "polymer-gfx-gl/gl-post-chain.hpp"
#include "polymer-gfx-gl/gl-render-state.hpp"
#include "polymer-gfx-gl/gl-render-target.hpp"

#include "polymer-engine/renderer/render-frame.hpp"
#include "polymer-engine/renderer/frame-uniforms.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// The renderer core (RENDERER_REVIEW.md §5.2-5.5). It uploads the uniform blocks of renderer_bindings.glsl
// (frame-uniforms.hpp) and draws with the material programs. Asset-free, like render-frame.hpp: it never includes
// object.hpp, ecs/, asset/, material.hpp, shader*.hpp or logging.
// - One renderer per GL context: its framebuffers and VAOs belong to the context it first rendered in.
// - GL state: render() snapshots the caller's state on entry and restores it on exit (gl_state_snapshot, §5.4), then
//   binds sampler 0 on units 0-22. Textures on units 1-22 and UBO bindings 0-2 are clobbered. Inside, every pass sets
//   all the state it reads. Every target is linear; only the post chain switches GL_FRAMEBUFFER_SRGB, off while it
//   runs, so the present writes the encoded display unchanged.
// - Texture units: materials 0-15; frame 16 shadow array through a compare sampler (LEQUAL, LINEAR, CLAMP_TO_BORDER,
//   border 1), 17 the same array raw (NEAREST, CLAMP_TO_EDGE), 18 irradiance, 19 radiance, 20 DFG LUT, 21 scene colour,
//   22 scene depth, with 1x1 dummies (depth dummies hold 1.0; the dummy array takes the same samplers). The shaders
//   declare them with layout(binding) in renderer_bindings.glsl.
// - Lights: at most 4 directional and 4 point lights, and every one lights the scene. shadow_light in
//   [-1, directional.size()), so a frame without a directional light sets -1. Only that light casts the shadow; the
//   uploaded shadow_light is -1 when the frame is unshadowed.
// - Targets are lazy, at render_size(): MSAA only when samples > 1, the resolve target always, the scene-colour copy on
//   demand at 1 sample, the shadow array on the first shadowed frame (one layer per cascade, or one for a bounds fit),
//   the post chain's display and ping targets.
//   Outputs are valid until the next render() or release_targets().
// - A draw_item's mesh must stay unchanged until render() returns. Casters are triangle meshes with
//   item.cast_shadow && material.cast_shadows, drawn with cull none and settings.shadow.polygon_offset once per shadow
//   layer (depth_only, no geometry shader), so open sheets and cards cast from either side.
// - A translucent item whose material culls nothing (double-sided) is drawn twice after one bind(): back faces (cull
//   front), then front faces (cull back). The forward material shaders shade a back face with the reversed normal.
// - custom_draw is for meshless or full-screen passes only: render() applies its raster and calls draw(ctx) inside the
//   scene pass, in queue order; it binds its own program and has no PerObject block of its own.
// - Post (post_chain, gl-post-chain.hpp): after the resolve, settings.hdr_passes run on the resolved colour, the display
//   transform writes the RGBA8 display target at render size, settings.display_passes run on it, and the result is
//   presented into out.rect of out.framebuffer: texel for texel at supersample 1, bilinear above. Nothing is cleared.

namespace polymer
{
    enum class shadow_filter : uint32_t { hard, pcf3x3 };     // lib/shadow.glsl; each tap is a hardware 2x2 PCF

    // cascades: num_cascades layers split along a perspective view (fit_shadow_cascades); an orthographic projection has
    // no vfov and gets wrong cascades. bounds: one orthographic layer fitted to the caller's world-space box
    // (fit_shadow_bounds), for any view; the caller keeps its own bounds math. PerFrame carries it as cascade 0 with a
    // split over every view depth and cascade 1 with an empty split, so lib/shadow.glsl reads both fits unchanged.
    enum class shadow_fit : uint32_t { cascades, bounds };

    struct shadow_settings
    {
        bool enabled = false;
        shadow_fit fit = shadow_fit::cascades;
        uint32_t resolution = 2048;     // texels per side of each layer; 2048: 16 MiB per D32F layer (two cascades: 32 MiB), allocated on the first shadowed frame
        float distance = 100.f;         // cascades: view-space depth where the last cascade ends, clamped to the view's far clip
        float split_lambda = 0.095f;    // cascades
        aabb_3d bounds;                 // bounds: holds every caster and receiver; min <= max with a non-zero extent across the shadow light's direction (not a flat box seen edge-on), or render() throws
        shadow_filter filter = shadow_filter::pcf3x3;
        float2 polygon_offset = {2.5f, 4.f};    // glPolygonOffset(factor, units) on every caster, which culls no face
        float bias = 0.0005f;           // subtracted from the receiver's light-space depth
    };

    struct renderer_settings
    {
        uint32_t msaa_samples = 4;
        uint32_t supersample = 1;
        shadow_settings shadow;
        display_transform display;
        std::vector<std::shared_ptr<post_pass>> hdr_passes;
        std::vector<std::shared_ptr<post_pass>> display_passes;
    };

    struct frame_outputs
    {
        GLuint hdr = 0;                 // RGBA16F, the resolved scene before the HDR passes
        GLuint depth = 0;               // D32F
        GLuint display = 0;             // RGBA8 display-encoded, after the display passes: what render() presented
        int2 render_size = {0, 0};
        float gpu_ms = 0.f;             // 0 until the first timestamp result arrives
        float cpu_ms = 0.f;
    };

    struct draw_record
    {
        render_queue queue = render_queue::opaque;
        int32_t sort_key = 0;
        uint32_t index = 0;             // into frame.items, or frame.custom when custom
        bool custom = false;
    };

    // Stable order on (queue, sort_key): items before custom draws on ties, then submission order
    inline std::vector<draw_record> make_draw_order(const frame_input & frame)
    {
        std::vector<draw_record> order;
        order.reserve(frame.items.size() + frame.custom.size());
        for (size_t i = 0; i < frame.items.size(); ++i)
        {
            order.push_back({frame.items[i].material.get().queue, frame.items[i].sort_key, static_cast<uint32_t>(i), false});
        }
        for (size_t i = 0; i < frame.custom.size(); ++i)
        {
            order.push_back({frame.custom[i].queue, frame.custom[i].sort_key, static_cast<uint32_t>(i), true});
        }
        std::stable_sort(order.begin(), order.end(), [](const draw_record & a, const draw_record & b)
        {
            if (a.queue != b.queue) return a.queue < b.queue;
            return a.sort_key < b.sort_key;
        });
        return order;
    }

    class pbr_renderer
    {
        std::string asset_dir;

        // Invariant: initialized <=> the programs, LUT, dummies, samplers and UBOs below exist
        bool initialized = false;
        gl_shader shadow_program;
        gl_texture_2d dfg_lut;
        gl_texture_2d_array dummy_shadow;
        gl_texture_cube dummy_cube;
        gl_texture_2d dummy_color;
        gl_texture_2d dummy_depth;
        gl_sampler shadow_compare_sampler;  // unit 16
        gl_sampler shadow_depth_sampler;    // unit 17
        gl_buffer frame_ubo;            // frame_uniforms::per_frame, per_view and per_object
        gl_buffer view_ubo;
        gl_buffer object_ubo;
        std::unique_ptr<gl_gpu_timestamps> gpu_timer;

        gl_render_target msaa;
        gl_render_target resolve;
        gl_render_target scene_copy;
        gl_texture_2d_array shadow_array;
        std::array<gl_framebuffer, frame_uniforms::num_cascades> shadow_layers;     // layer c of shadow_array as depth; past its layers, none
        post_chain post;                // owns the renderer's full-screen VAO

        void initialize();
        void ensure_shadow_array(uint32_t resolution, uint32_t layers);

    public:

        explicit pbr_renderer(const std::string & polymer_asset_dir);   // makes no GL calls
        frame_outputs render(const frame_input & frame, const renderer_settings & settings, const output_target & out);
        int2 render_size(const renderer_settings & settings, const output_target & out) const;   // int2(out.rect.z, out.rect.w) * supersample
        void release_targets();         // MSAA, resolve, scene-copy and post targets and the shadow array; programs, LUT, dummies, samplers and UBOs stay
    };
}

#endif // end polymer_renderer_pbr_hpp
