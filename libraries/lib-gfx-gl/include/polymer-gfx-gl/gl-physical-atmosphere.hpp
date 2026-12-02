#pragma once

#ifndef polymer_gl_physical_atmosphere_hpp
#define polymer_gl_physical_atmosphere_hpp

#include "polymer-gfx-gl/gl-api.hpp"
#include "polymer-gfx-gl/gl-shader-assembly.hpp"

#include <stdexcept>
#include <string>

// gl_physical_atmosphere: the per-frame state of a physical sky over a spherical planet (air, dust and ozone; sunlight in
// closed form; multiple scattering after Hillaire 2020), moved from plotter-2024 sand_dunes' 3D view (original code; the
// model is documented in shaders/lib/atmosphere.glsl). update() runs one compute dispatch of one work group
// (shaders/atmosphere/atmosphere_frame_comp.glsl) that writes lib/atmosphere.glsl's atmosphere_frame into a std140
// buffer: the sun, haze and eye height it was made for, the sun's irradiance at the eye's altitude, multiple scattering
// at five altitudes, the sky's irradiance as L1 spherical harmonics and an analytic exposure (0.30 over the luminance of
// level ground of albedo 0.40 in the open, times exp2(exposure_ev)).
//
// - Frame: y up, meters, the planet's surface at y = 0; toward_sun is a unit vector; eye_height_m is the eye's y.
// - Cache: update() dispatches only when an input differs from the one the frame was made for (exact comparison).
//   exposure_ev is an input because the exposure is part of the frame.
// - Shaders include lib/atmosphere.glsl, declare `layout(std140, binding = B) uniform atmosphere_block { atmosphere_frame
//   u_atmosphere; };` and pass u_atmosphere to sky_radiance, sun_transmittance, through_air and sky_irradiance after
//   bind_frame(B).
// - Invariants: the constructor makes no GL call; the first update() compiles the program (a missing or failing shader
//   throws) and allocates the buffer at the size of the struct (std140). frame_valid <=> the buffer holds the frame
//   of the inputs stored beside it.
// - GL state: an update() that dispatches leaves its program current and shader storage binding 0 on the frame;
//   bind_frame() sets uniform buffer binding B. Nothing else changes.

namespace polymer
{
    class gl_physical_atmosphere
    {
        std::string asset_dir;

        bool initialized = false;
        gl_shader_compute program;
        gl_buffer frame;            // std140 atmosphere_frame, written by the dispatch, read as a uniform block

        bool frame_valid = false;
        float3 frame_sun_dir = {0.0f, 0.0f, 0.0f};
        float frame_haze = 0.0f;
        float frame_eye_height = 0.0f;
        float frame_exposure_ev = 0.0f;

    public:

        explicit gl_physical_atmosphere(const std::string & polymer_asset_dir) : asset_dir(polymer_asset_dir) {}

        // The frame for a sun toward `toward_sun`, dust haze 0..1, the eye at eye_height_m and exposure_ev on top of the
        // analytic exposure
        void update(const float3 & toward_sun, float haze, float eye_height_m, float exposure_ev)
        {
            if (!initialized)
            {
                const std::string path = asset_dir + "/shaders/atmosphere/atmosphere_frame_comp.glsl";
                try
                {
                    program = gl_shader_compute(assemble_shader_source({path}, {asset_dir + "/shaders"}, {}).text);
                }
                catch (const std::exception & e)
                {
                    throw std::runtime_error("gl_physical_atmosphere: " + path + ": " + e.what());
                }
                // The writer's block reports the bytes up to its last member; a reader's block holds the whole struct,
                // which std140 pads to a multiple of 16
                const GLuint block = glGetProgramResourceIndex(program.handle(), GL_SHADER_STORAGE_BLOCK, "atmosphere_frame_out");
                const GLenum property = GL_BUFFER_DATA_SIZE;
                GLint bytes = 0;
                glGetProgramResourceiv(program.handle(), GL_SHADER_STORAGE_BLOCK, block, 1, &property, 1, nullptr, &bytes);
                frame.set_buffer_data((bytes + 15) / 16 * 16, nullptr, GL_DYNAMIC_COPY);
                initialized = true;
            }
            if (frame_valid && toward_sun == frame_sun_dir && haze == frame_haze && eye_height_m == frame_eye_height && exposure_ev == frame_exposure_ev) return;

            program.uniform("u_sun_dir", toward_sun);
            program.uniform("u_haze", haze);
            program.uniform("u_eye_height", eye_height_m);
            program.uniform("u_exposure_ev", exposure_ev);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, frame);
            program.dispatch(1, 1, 1);
            glMemoryBarrier(GL_UNIFORM_BARRIER_BIT);

            frame_valid = true;
            frame_sun_dir = toward_sun;
            frame_haze = haze;
            frame_eye_height = eye_height_m;
            frame_exposure_ev = exposure_ev;
        }

        // Uniform buffer binding `binding` on the frame; valid after the first update()
        void bind_frame(GLuint binding) const { glBindBufferBase(GL_UNIFORM_BUFFER, binding, frame); }
    };

} // end namespace polymer

#endif // end polymer_gl_physical_atmosphere_hpp
