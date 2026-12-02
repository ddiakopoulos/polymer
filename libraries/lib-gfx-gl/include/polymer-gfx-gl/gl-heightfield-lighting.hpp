#pragma once

#ifndef polymer_gl_heightfield_lighting_hpp
#define polymer_gl_heightfield_lighting_hpp

#include "polymer-gfx-gl/gl-api.hpp"
#include "polymer-gfx-gl/gl-shader-assembly.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>

// gl_heightfield_lighting: the light field of a square heightfield under one directional light with an angular sun (a
// disc of sun_radius_rad), moved verbatim from plotter-2024 sand_dunes' 3D view (original code). update() runs:
// - shaders/heightfield/hf_shadow_comp.glsl: the shadow heights of the sun's upper and lower limb,
//   S(x) = max over j >= 1 of h(x + j d) - j drop, by log-doubling (the horizon map of Snyder & Nowrouzezahrai 2008,
//   for one light): doublings + 1 dispatches into two RG32F ping-pong textures, doublings being the fewest that let
//   the lower limb's ray clear max_height_m (sand: 10-12 at a 10 degree sun). A step is one texel along the grid axis
//   nearer the sun's azimuth;
// - shaders/heightfield/hf_light_comp.glsl: the light field, RGBA16F with a full mip chain: R, G = how far the surface
//   lies under the two limbs' shadow heights (meters, positive = hidden), B = sky visibility (the GTAO slice integral of
//   Jimenez et al. 2016 over 8 azimuths out to 120 m), A = direct sun arriving (visible share of the disc times n.l).
// Shaders shade with it through lib/heightfield.glsl (hf_light_at, hf_sun_share, hf_sky_and_bounce).
//
// - Frame: heights in meters, y up; the height texture spans extent_m along x (u) and z (v); toward_sun is a unit
//   vector in that frame. height_lod is the mip of height_texture with about resolution^2 texels. The passes sample
//   it filtered, so its wrap (GL_REPEAT for a periodic domain) is the caller's; `periodic` sets the wrap of this
//   class's textures to match.
// - Invariants: initialized <=> both programs exist; resolution > 0 <=> the three textures hold resolution^2 storage.
//   The constructor makes no GL call; the programs compile on the first update() (a missing or failing shader throws).
//   update() allocates the textures when the resolution changes, so light_field() is valid until an update() at another
//   resolution or release().
// - GL state: update() leaves the light program current, texture units 0-1 and image unit 0 bound to its inputs and
//   output; it changes nothing else.

namespace polymer
{
    inline int32_t heightfield_mip_levels(int32_t size) { return static_cast<int32_t>(std::floor(std::log2(static_cast<float>(size)))) + 1; }

    inline gl_shader_compute compile_heightfield_program(const std::string & path)
    {
        try
        {
            return gl_shader_compute(read_shader_source_file(path));
        }
        catch (const std::exception & e)
        {
            throw std::runtime_error("gl_heightfield_lighting: " + path + ": " + e.what());
        }
    }

    // Immutable square storage, linear filtering, trilinear when it has mips
    inline void allocate_heightfield_texture(gl_texture_2d & texture, int32_t size, GLenum format, int32_t levels)
    {
        texture.allocate(size, size, format, levels);
        glTextureParameteri(texture, GL_TEXTURE_MIN_FILTER, levels > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
        glTextureParameteri(texture, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    }

    class gl_heightfield_lighting
    {
        std::string asset_dir;

        bool initialized = false;
        gl_shader_compute shadow_program;
        gl_shader_compute light_program;

        int32_t resolution = 0;
        gl_texture_2d reach[2];     // RG32F: shadow heights of the upper and lower limb, ping-pong
        gl_texture_2d light;        // RGBA16F + mips: the light field

    public:

        explicit gl_heightfield_lighting(const std::string & polymer_asset_dir) : asset_dir(polymer_asset_dir) {}

        // The light field over `height_texture` (meters) on a size^2 grid, for a sun toward `toward_sun`. Nothing in the
        // heightfield stands above max_height_m.
        void update(GLuint height_texture, float height_lod, int32_t size, float extent_m, bool periodic, const float3 & toward_sun, float max_height_m, float sun_radius_rad = 0.00465f)
        {
            if (size <= 0 || !(extent_m > 0.0f)) throw std::invalid_argument("gl_heightfield_lighting: empty light grid or extent");

            if (!initialized)
            {
                const std::string shaders = asset_dir + "/shaders/heightfield/";
                shadow_program = compile_heightfield_program(shaders + "hf_shadow_comp.glsl");
                light_program = compile_heightfield_program(shaders + "hf_light_comp.glsl");
                initialized = true;
            }
            if (size != resolution)
            {
                allocate_heightfield_texture(reach[0], size, GL_RG32F, 1);
                allocate_heightfield_texture(reach[1], size, GL_RG32F, 1);
                allocate_heightfield_texture(light, size, GL_RGBA16F, heightfield_mip_levels(size));
                resolution = size;
            }
            const GLint wrap = periodic ? GL_REPEAT : GL_CLAMP_TO_EDGE;
            for (const GLuint texture : {reach[0].id(), reach[1].id(), light.id()})
            {
                glTextureParameteri(texture, GL_TEXTURE_WRAP_S, wrap);
                glTextureParameteri(texture, GL_TEXTURE_WRAP_T, wrap);
            }

            const int32_t n = resolution;
            const uint32_t groups = static_cast<uint32_t>(n + 31) / 32;   // the programs' 32 x 32 groups; texels past n return
            const float cell = extent_m / static_cast<float>(n);
            const GLbitfield barrier = GL_TEXTURE_FETCH_BARRIER_BIT | GL_SHADER_IMAGE_ACCESS_BARRIER_BIT;

            // One step toward the sun: a whole texel along the grid axis nearer its azimuth
            const float horizontal = std::sqrt(toward_sun[0] * toward_sun[0] + toward_sun[2] * toward_sun[2]);
            const float2 toward = horizontal > 1e-4f ? float2{toward_sun[0], toward_sun[2]} / horizontal : float2{1.0f, 0.0f};
            const float2 step_texels = toward / std::max(std::abs(toward[0]), std::abs(toward[1]));
            const float step_m = length(step_texels) * cell;
            const float elevation = std::asin(std::clamp(toward_sun[1], 0.0f, 1.0f));
            const float2 drop = {step_m * std::tan(std::min(elevation + sun_radius_rad, 1.5f)), step_m * std::tan(std::max(elevation - sun_radius_rad, 0.002f))};

            // Doubling passes until the lower limb's ray has cleared the tallest relief
            const int32_t doublings = std::clamp(static_cast<int32_t>(std::ceil(std::log2(std::max(max_height_m / drop[1], 2.0f)))), 1, heightfield_mip_levels(n) - 1);

            shadow_program.texture("u_relief_map", 0, height_texture, GL_TEXTURE_2D);
            shadow_program.uniform("u_size", n);
            shadow_program.uniform("u_relief_lod", height_lod);
            shadow_program.uniform("u_step_uv", step_texels / static_cast<float>(n));
            shadow_program.uniform("u_drop", drop);
            for (int32_t pass = 0; pass <= doublings; ++pass)
            {
                glBindImageTexture(0, reach[pass & 1], 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RG32F);
                shadow_program.texture("u_source", 1, reach[(pass + 1) & 1], GL_TEXTURE_2D);   // pass 0 does not read it
                shadow_program.uniform("u_pass", pass);
                shadow_program.uniform("u_span", pass == 0 ? 0.0f : static_cast<float>(1 << (pass - 1)));
                shadow_program.dispatch(groups, groups, 1);
                glMemoryBarrier(barrier);
            }

            glBindImageTexture(0, light, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
            light_program.texture("u_relief_map", 0, height_texture, GL_TEXTURE_2D);
            light_program.texture("u_reach", 1, reach[doublings & 1], GL_TEXTURE_2D);
            light_program.uniform("u_size", n);
            light_program.uniform("u_relief_lod", height_lod);
            light_program.uniform("u_cell", cell);
            light_program.uniform("u_extent", extent_m);
            light_program.uniform("u_sun_dir", float4{toward_sun[0], toward_sun[1], toward_sun[2], 0.0f});
            light_program.dispatch(groups, groups, 1);
            glMemoryBarrier(barrier);
            glGenerateTextureMipmap(light);
        }

        // RGBA16F with mips (see above); 0 before the first update() and after release()
        GLuint light_field() const { return resolution > 0 ? light.id() : 0; }

        // Frees the textures; the programs stay. The next update() allocates again.
        void release()
        {
            reach[0] = gl_texture_2d();
            reach[1] = gl_texture_2d();
            light = gl_texture_2d();
            resolution = 0;
        }
    };

} // end namespace polymer

#endif // end polymer_gl_heightfield_lighting_hpp
