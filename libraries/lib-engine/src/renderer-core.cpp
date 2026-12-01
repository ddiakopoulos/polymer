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

            gpu_timer.reset(new gl_gpu_timestamps(1, 3));
            initialized = true;
        }

        // Parameters as gl_texture_3d::setup set them for the old renderer's array: LINEAR, REPEAT on S, T and R
        void pbr_renderer::ensure_shadow_array(uint32_t resolution)
        {
            const GLsizei size = static_cast<GLsizei>(resolution);
            if (shadow_array.handle != 0 && shadow_array.width == size) return;
            shadow_array.allocate(size, size, uniforms::NUM_CASCADES, GL_DEPTH_COMPONENT32F, 1);
            glTextureParameteri(shadow_array, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTextureParameteri(shadow_array, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTextureParameteri(shadow_array, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTextureParameteri(shadow_array, GL_TEXTURE_WRAP_T, GL_REPEAT);
            glTextureParameteri(shadow_array, GL_TEXTURE_WRAP_R, GL_REPEAT);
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
            if (lights.directional.size() > 4 || lights.points.size() > static_cast<size_t>(uniforms::MAX_POINT_LIGHTS))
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
                                               static_cast<float>(settings.shadow.resolution), settings.shadow.split_lambda, uniforms::NUM_CASCADES);
            }

            // The old layout: only directional[0] lights the scene, and shadow_light -1 never drops it
            uniforms::per_scene scene_block = {};
            scene_block.time = frame.time;
            scene_block.resolution = float2(size);
            scene_block.invResolution = 1.f / scene_block.resolution;
            scene_block.activePointLights = static_cast<int>(lights.points.size());
            scene_block.sunlightActive = lights.directional.empty() ? 0 : 1;
            if (!lights.directional.empty())
            {
                scene_block.directional_light.color = lights.directional[0].color;
                scene_block.directional_light.direction = lights.directional[0].direction;
                scene_block.directional_light.amount = lights.directional[0].intensity;
            }
            for (size_t i = 0; i < lights.points.size(); ++i)
            {
                scene_block.point_lights[i].color = lights.points[i].color;
                scene_block.point_lights[i].position = lights.points[i].position;
                scene_block.point_lights[i].radius = lights.points[i].radius;
            }
            if (shadowed)
            {
                for (int c = 0; c < uniforms::NUM_CASCADES; c++)
                {
                    scene_block.cascadesPlane[c] = float4(cascades.split_planes[c].x, cascades.split_planes[c].y, 0, 0);
                    scene_block.cascadesMatrix[c] = cascades.shadow_matrices[c];
                    scene_block.cascadesNear[c] = cascades.near_planes[c];
                    scene_block.cascadesFar[c] = cascades.far_planes[c];
                }
            }
            scene_ubo.set_buffer_data(sizeof(scene_block), &scene_block, GL_STREAM_DRAW);

            const render_view & view = frame.view;
            uniforms::per_view view_block = {};
            view_block.view = view.view;
            view_block.viewProj = view.projection * view.view;
            view_block.eyePos = float4(view.eye, 1);
            const float one_minus_far_near = 1.0f - view.far_clip / view.near_clip;
            const float far_near = view.far_clip / view.near_clip;
            view_block.zBufferParams = float4(one_minus_far_near, far_near, one_minus_far_near / view.far_clip, far_near / view.far_clip);   // x = 1-far/near, y = far/near, z = x/far, w = y/far
            view_block.projectionParams = float4(1, view.near_clip, view.far_clip, 1.f / view.far_clip);                                       // x = 1 (-1 if flipped), y = near, z = far, w = 1/far
            view_ubo.set_buffer_data(sizeof(view_block), &view_block, GL_STREAM_DRAW);

            glBindBufferBase(GL_UNIFORM_BUFFER, uniforms::per_scene::binding, scene_ubo);
            glBindBufferBase(GL_UNIFORM_BUFFER, uniforms::per_view::binding, view_ubo);
            glBindBufferBase(GL_UNIFORM_BUFFER, uniforms::per_object::binding, object_ubo);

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
                shadow_program.uniform("u_cascadeViewMatrixArray", uniforms::NUM_CASCADES, cascades.view_matrices);
                shadow_program.uniform("u_cascadeProjMatrixArray", uniforms::NUM_CASCADES, cascades.proj_matrices);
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

                uniforms::per_object object_block = {};
                object_block.modelMatrix = item.world;
                object_block.modelMatrixIT = inverse(transpose(item.world));
                object_block.modelViewMatrix = view.view * item.world;
                object_block.receiveShadow = static_cast<float>(item.receive_shadow);
                object_ubo.set_buffer_data(sizeof(object_block), &object_block, GL_STREAM_DRAW);

                gl_shader & program = material.bind(item, ctx);
                program.bind();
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
