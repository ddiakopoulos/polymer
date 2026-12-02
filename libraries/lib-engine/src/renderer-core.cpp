#include "polymer-engine/renderer/renderer-core.hpp"
#include "polymer-engine/renderer/shadow-cascades.hpp"
#include "polymer-engine/renderer/dfg-lut.hpp"

#include "polymer-gfx-gl/gl-procedural-mesh.hpp"
#include "polymer-gfx-gl/gl-shader-assembly.hpp"

#include <stdexcept>

using namespace polymer;

// The core's own programs: assembled like a gl_shader_asset variant with no defines, never hot-reloaded
inline gl_shader compile_core_program(const std::string & label, const std::string & vertex, const std::string & fragment, const std::string & geometry, const std::vector<std::string> & include_dirs)
{
    try
    {
        const std::string vertex_text = assemble_shader_source({vertex}, include_dirs, {}).text;
        const std::string fragment_text = assemble_shader_source({fragment}, include_dirs, {}).text;
        const std::string geometry_text = geometry.empty() ? std::string() : assemble_shader_source({geometry}, include_dirs, {}).text;
        gl_shader program(vertex_text, fragment_text, geometry_text);
        check_sampler_budget(program.handle(), label);
        return program;
    }
    catch (const std::exception & e)
    {
        throw std::runtime_error("pbr_renderer: " + label + ": " + e.what());
    }
}

// The cascade geometry shader takes triangles
inline bool is_triangle_mode(GLenum mode) { return mode == GL_TRIANGLES || mode == GL_TRIANGLE_STRIP || mode == GL_TRIANGLE_FAN; }

// Clears and blits obey the scissor test and the write masks
inline void enable_full_writes()
{
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
}

namespace polymer
{
    namespace next
    {
        pbr_renderer::pbr_renderer(const std::string & polymer_asset_dir) : asset_dir(polymer_asset_dir) {}

        int2 pbr_renderer::render_size(const renderer_settings & settings, const output_target & out) const
        {
            return int2(out.rect.z, out.rect.w) * static_cast<int>(settings.supersample);
        }

        void pbr_renderer::initialize()
        {
            GLint max_units = 0;
            glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &max_units);
            if (max_units < 23) throw std::runtime_error("pbr_renderer: GL_MAX_TEXTURE_IMAGE_UNITS is " + std::to_string(max_units) + ", the frame units need 23");

            const std::string shaders = asset_dir + "/shaders";
            shadow_program = compile_core_program("shadow program", shaders + "/renderer/shadowcascade_vert.glsl", shaders + "/renderer/shadowcascade_frag.glsl",
                                                  shaders + "/renderer/shadowcascade_geom.glsl", {shaders + "/renderer"});
            tonemap_program = compile_core_program("tonemap program", shaders + "/renderer/post_tonemap_vert.glsl", shaders + "/renderer/post_tonemap_frag.glsl",
                                                   std::string(), {shaders});   // includes lib/tonemap.glsl
            post_quad = make_fullscreen_quad();
            dfg_lut = generate_dfg_lut(128);

            const float depth_one = 1.f;
            const float black[4] = {0.f, 0.f, 0.f, 0.f};
            dummy_shadow.allocate(1, 1, 1, GL_DEPTH_COMPONENT32F, 1);
            glClearTexImage(dummy_shadow, 0, GL_DEPTH_COMPONENT, GL_FLOAT, &depth_one);
            dummy_cube.setup(1, 1, GL_RGBA16F, 1);
            glClearTexImage(dummy_cube, 0, GL_RGBA, GL_FLOAT, black);
            dummy_color.allocate(1, 1, GL_RGBA16F, 1);
            glClearTexImage(dummy_color, 0, GL_RGBA, GL_FLOAT, black);
            dummy_depth.allocate(1, 1, GL_DEPTH_COMPONENT32F, 1);
            glClearTexImage(dummy_depth, 0, GL_DEPTH_COMPONENT, GL_FLOAT, &depth_one);

            shadow_compare_sampler.setup(GL_LINEAR, GL_LINEAR, GL_CLAMP_TO_BORDER);
            shadow_compare_sampler.set_border_color(float4(1.f, 1.f, 1.f, 1.f));
            shadow_compare_sampler.set_compare(GL_LEQUAL);
            shadow_depth_sampler.setup(GL_NEAREST, GL_NEAREST, GL_CLAMP_TO_EDGE);

            gpu_timer.reset(new gl_gpu_timestamps(1, 3));
            initialized = true;
        }

        // No texture parameters: units 16 and 17 sample it through the shadow samplers
        void pbr_renderer::ensure_shadow_array(uint32_t resolution)
        {
            const GLsizei size = static_cast<GLsizei>(resolution);
            if (shadow_array.handle != 0 && shadow_array.width == size) return;
            shadow_array.allocate(size, size, frame_uniforms::num_cascades, GL_DEPTH_COMPONENT32F, 1);
            glNamedFramebufferTexture(shadow_framebuffer, GL_DEPTH_ATTACHMENT, shadow_array, 0);
            if (glCheckNamedFramebufferStatus(shadow_framebuffer, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) throw std::runtime_error("pbr_renderer: incomplete shadow framebuffer");
        }

        void pbr_renderer::release_targets()
        {
            msaa.release();
            resolve.release();
            post.release();
            scene_copy.release();
            shadow_array = gl_texture_2d_array();
            shadow_framebuffer = gl_framebuffer();
        }

        frame_outputs pbr_renderer::render(const frame_input & frame, const renderer_settings & settings, const output_target & out)
        {
            const frame_lights & lights = frame.lights;
            const int32_t directional_count = static_cast<int32_t>(lights.directional.size());
            if (lights.directional.size() > frame_uniforms::max_directional_lights || lights.points.size() > frame_uniforms::max_point_lights)
            {
                throw std::invalid_argument("pbr_renderer: " + std::to_string(lights.directional.size()) + " directional and " + std::to_string(lights.points.size()) + " point lights, at most 4 of each");
            }
            if (lights.shadow_light < -1 || lights.shadow_light >= directional_count)
            {
                throw std::invalid_argument("pbr_renderer: shadow_light " + std::to_string(lights.shadow_light) + " with " + std::to_string(directional_count) + " directional lights");
            }
            const int2 size = render_size(settings, out);
            if (size.x <= 0 || size.y <= 0) throw std::invalid_argument("pbr_renderer: empty render size " + std::to_string(size.x) + "x" + std::to_string(size.y));

            simple_cpu_timer cpu_timer;
            cpu_timer.start();
            const gl_state_snapshot entry = capture_gl_state();
            if (!initialized) initialize();
            gpu_timer->begin(0);
            glBindSamplers(0, 23, nullptr);

            const bool multisampled = settings.msaa_samples > 1;
            if (multisampled) msaa.ensure(size, settings.msaa_samples, {GL_RGBA16F}, GL_DEPTH_COMPONENT32F);
            else msaa.release();
            resolve.ensure(size, 1, {GL_RGBA16F}, GL_DEPTH_COMPONENT32F);
            if (settings.tonemap.enabled) post.ensure(size, 1, {GL_RGBA32F}, 0);
            else post.release();

            const bool shadowed = settings.shadow.enabled && lights.shadow_light >= 0;
            shadow_cascades cascades;
            if (shadowed)
            {
                ensure_shadow_array(settings.shadow.resolution);
                cascades = fit_shadow_cascades(frame.view.view, frame.view.near_clip, frame.view.far_clip, aspect_from_projection(frame.view.projection),
                                               vfov_from_projection(frame.view.projection), lights.directional[lights.shadow_light].direction,
                                               static_cast<float>(settings.shadow.resolution), settings.shadow.split_lambda, frame_uniforms::num_cascades);
            }

            // Unshadowed frames upload shadow_light -1 and zero cascades
            frame_uniforms::per_frame frame_block = {};
            for (size_t i = 0; i < lights.directional.size(); ++i)
            {
                frame_block.directional[i].direction = float4(lights.directional[i].direction, 0);
                frame_block.directional[i].color = float4(lights.directional[i].color, lights.directional[i].intensity);
            }
            for (size_t i = 0; i < lights.points.size(); ++i)
            {
                frame_block.points[i].position = float4(lights.points[i].position, lights.points[i].radius);
                frame_block.points[i].color = float4(lights.points[i].color, 0);
            }
            frame_block.hemisphere_up = float4(lights.ambient.up, 0);
            frame_block.hemisphere_sky = float4(lights.ambient.sky, 0);
            frame_block.hemisphere_ground = float4(lights.ambient.ground, 0);
            if (shadowed)
            {
                for (uint32_t c = 0; c < frame_uniforms::num_cascades; ++c)
                {
                    frame_block.cascade_view_proj[c] = cascades.shadow_matrices[c];
                    frame_block.cascade_split[c] = float4(cascades.split_planes[c].x, cascades.split_planes[c].y, 0, 0);
                }
            }
            frame_block.directional_count = directional_count;
            frame_block.point_count = static_cast<int32_t>(lights.points.size());
            frame_block.shadow_light = shadowed ? lights.shadow_light : -1;
            frame_block.shadow_filter = static_cast<int32_t>(settings.shadow.filter);
            frame_block.shadow_bias = settings.shadow.bias;
            frame_block.time = frame.time;
            frame_block.render_size = float2(size);
            frame_block.inv_render_size = 1.f / frame_block.render_size;
            frame_ubo.set_buffer_data(sizeof(frame_block), &frame_block, GL_STREAM_DRAW);

            const render_view & view = frame.view;
            frame_uniforms::per_view view_block = {};
            view_block.view = view.view;
            view_block.projection = view.projection;
            view_block.view_proj = view.projection * view.view;
            view_block.inv_view_proj = inverse(view_block.view_proj);
            view_block.eye = float4(view.eye, 1);
            view_block.near_clip = view.near_clip;
            view_block.far_clip = view.far_clip;
            view_ubo.set_buffer_data(sizeof(view_block), &view_block, GL_STREAM_DRAW);

            glBindBufferBase(GL_UNIFORM_BUFFER, frame_uniforms::per_frame_binding, frame_ubo);
            glBindBufferBase(GL_UNIFORM_BUFFER, frame_uniforms::per_view_binding, view_ubo);
            glBindBufferBase(GL_UNIFORM_BUFFER, frame_uniforms::per_object_binding, object_ubo);

            const float depth_one = 1.f;
            if (shadowed)
            {
                const GLsizei resolution = static_cast<GLsizei>(settings.shadow.resolution);
                glBindFramebuffer(GL_FRAMEBUFFER, shadow_framebuffer);
                glViewport(0, 0, resolution, resolution);
                glDisable(GL_SCISSOR_TEST);
                glFrontFace(GL_CCW);
                raster_state caster;
                caster.cull = cull_mode::front;
                apply_raster_state(caster);
                glClearNamedFramebufferfv(shadow_framebuffer, GL_DEPTH, 0, &depth_one);

                shadow_program.bind();
                shadow_program.uniform("u_cascadeViewMatrixArray", frame_uniforms::num_cascades, cascades.view_matrices);
                shadow_program.uniform("u_cascadeProjMatrixArray", frame_uniforms::num_cascades, cascades.proj_matrices);
                for (const draw_item & item : frame.items)
                {
                    if (!item.cast_shadow || !item.material.get().cast_shadows || !is_triangle_mode(item.mesh.get().get_draw_mode())) continue;
                    shadow_program.uniform("u_modelShadowMatrix", item.world);
                    item.mesh.get().draw_elements();
                }
            }

            const GLuint shadow_texture = shadowed ? shadow_array.handle : dummy_shadow.handle;
            glBindTextureUnit(16, shadow_texture);
            glBindTextureUnit(17, shadow_texture);
            glBindSampler(16, shadow_compare_sampler);
            glBindSampler(17, shadow_depth_sampler);
            glBindTextureUnit(18, frame.ibl.irradiance != 0 ? frame.ibl.irradiance : dummy_cube.id());
            glBindTextureUnit(19, frame.ibl.radiance != 0 ? frame.ibl.radiance : dummy_cube.id());
            glBindTextureUnit(20, dfg_lut);
            glBindTextureUnit(21, dummy_color);
            glBindTextureUnit(22, dummy_depth);

            const gl_render_target & scene_target = multisampled ? msaa : resolve;
            glBindFramebuffer(GL_FRAMEBUFFER, scene_target.framebuffer());
            glViewport(0, 0, size.x, size.y);
            enable_full_writes();
            glFrontFace(GL_CCW);
            glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
            set_gl_capability(GL_MULTISAMPLE, multisampled);
            glEnable(GL_PROGRAM_POINT_SIZE);
            glClearNamedFramebufferfv(scene_target.framebuffer(), GL_COLOR, 0, frame.clear_color.data());
            glClearNamedFramebufferfv(scene_target.framebuffer(), GL_DEPTH, 0, &depth_one);

            draw_context ctx;
            ctx.view = frame.view;
            ctx.render_size = size;
            ctx.time = frame.time;

            bool scene_color_copied = false;
            for (const draw_record & record : make_draw_order(frame))
            {
                if (record.custom)
                {
                    const custom_draw & draw = frame.custom[record.index];
                    apply_raster_state(draw.raster);
                    if (draw.draw) draw.draw(ctx);
                    continue;
                }

                const draw_item & item = frame.items[record.index];
                base_material & material = item.material.get();

                // A material must not sample the target it draws into: with MSAA the resolve is the copy, at 1 sample a lazy copy
                if (material.reads_scene_color && !scene_color_copied)
                {
                    enable_full_writes();
                    const gl_render_target & copy = multisampled ? resolve : scene_copy;
                    if (multisampled) msaa.resolve_to(resolve);
                    else
                    {
                        scene_copy.ensure(size, 1, {GL_RGBA16F}, GL_DEPTH_COMPONENT32F);
                        resolve.resolve_to(scene_copy);
                    }
                    glBindTextureUnit(21, copy.color());
                    glBindTextureUnit(22, copy.depth());
                    scene_color_copied = true;
                }

                apply_raster_state(material.raster);

                frame_uniforms::per_object object_block = {};
                object_block.model = item.world;
                object_block.model_it = inverse(transpose(item.world));
                object_block.model_view = view.view * item.world;
                object_block.color = item.color;
                object_block.receive_shadow = static_cast<float>(item.receive_shadow);
                object_ubo.set_buffer_data(sizeof(object_block), &object_block, GL_STREAM_DRAW);

                gl_shader & program = material.bind(item, ctx);
                program.bind();

                // A double-sided translucent item draws its back faces first, so a closed surface blends far wall then near wall
                if (material.queue == render_queue::translucent && material.raster.cull == cull_mode::none)
                {
                    raster_state sided = material.raster;
                    sided.cull = cull_mode::front;
                    apply_raster_state(sided);
                    item.mesh.get().draw_elements();
                    sided.cull = cull_mode::back;
                    apply_raster_state(sided);
                }
                item.mesh.get().draw_elements();
            }

            if (multisampled)
            {
                enable_full_writes();
                msaa.resolve_to(resolve);
            }

            if (settings.tonemap.enabled)
            {
                glBindFramebuffer(GL_FRAMEBUFFER, post.framebuffer());
                glViewport(0, 0, size.x, size.y);
                enable_full_writes();
                raster_state fullscreen;
                fullscreen.cull = cull_mode::none;
                fullscreen.depth_test = false;
                fullscreen.depth_write = false;
                apply_raster_state(fullscreen);

                tonemap_program.bind();
                tonemap_program.uniform("u_exposure", settings.tonemap.exposure);
                tonemap_program.uniform("u_gamma", settings.tonemap.gamma);
                tonemap_program.uniform("u_tonemapMode", static_cast<int>(settings.tonemap.mode));
                tonemap_program.texture("s_texColor", 0, resolve.color(), GL_TEXTURE_2D);
                post_quad.draw_elements();
            }

            gpu_timer->end(0);
            gpu_timer->end_frame();
            restore_gl_state(entry, 23);
            cpu_timer.stop();

            frame_outputs outputs;
            outputs.hdr = resolve.color();
            outputs.depth = resolve.depth();
            outputs.display = settings.tonemap.enabled ? post.color() : 0;
            outputs.render_size = size;
            outputs.gpu_ms = std::max(gpu_timer->last_ms(0), 0.f);
            outputs.cpu_ms = static_cast<float>(cpu_timer.elapsed_ms());
            return outputs;
        }
    }
}
