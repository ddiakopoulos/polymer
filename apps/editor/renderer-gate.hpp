#pragma once

#ifndef polymer_editor_renderer_gate_hpp
#define polymer_editor_renderer_gate_hpp

#include "polymer-engine/renderer/renderer-core.hpp"
#include "polymer-gfx-gl/gl-mesh-util.hpp"
#include "polymer-gfx-gl/gl-shader-assembly.hpp"
#include "gfx-gate.hpp"

#include <array>
#include <memory>
#include <string>
#include <vector>

// The renderer gate (pc4-plan.md S5), run inside the shader gate on the editor's context and counted in its tally:
// next::pbr_renderer drawing test materials (renderer_vert.glsl + a constant or a scene-colour fragment), checked with raw
// glGet* calls and texture readbacks, plus make_draw_order and check_sampler_budget on their own. Failures print through
// gfx_gate_check. The scene: a camera at (0, 0, 2) looking
// down -z, a triangle at z = 0 over the centre pixel and no corner, a backdrop quad at z = -1 over the whole view.

// GL state read inside a material's bind() or a custom draw's callback
struct renderer_gate_observation
{
    std::string id;
    bool cull = false;
    GLint cull_face = 0;
    bool blend = false;
    bool depth_test = false;
    GLint depth_func = 0;
    bool depth_write = false;
    std::array<GLint, 7> frame_units = {0, 0, 0, 0, 0, 0, 0};   // units 16..22, each read on its expected target
    GLint shadow_width = 0;                                      // of the array on unit 16
};

inline renderer_gate_observation renderer_gate_observe(const std::string & id)
{
    renderer_gate_observation o;
    o.id = id;
    o.cull = glIsEnabled(GL_CULL_FACE) == GL_TRUE;
    o.cull_face = gfx_gate_integer(GL_CULL_FACE_MODE);
    o.blend = glIsEnabled(GL_BLEND) == GL_TRUE;
    o.depth_test = glIsEnabled(GL_DEPTH_TEST) == GL_TRUE;
    o.depth_func = gfx_gate_integer(GL_DEPTH_FUNC);
    GLboolean depth_write = GL_FALSE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_write);
    o.depth_write = depth_write == GL_TRUE;

    const GLenum bindings[7] = {GL_TEXTURE_BINDING_2D_ARRAY, GL_TEXTURE_BINDING_2D_ARRAY, GL_TEXTURE_BINDING_CUBE_MAP, GL_TEXTURE_BINDING_CUBE_MAP,
                                GL_TEXTURE_BINDING_2D, GL_TEXTURE_BINDING_2D, GL_TEXTURE_BINDING_2D};
    const GLint active = gfx_gate_integer(GL_ACTIVE_TEXTURE);
    for (GLuint k = 0; k < 7; ++k)
    {
        glActiveTexture(GL_TEXTURE16 + k);
        o.frame_units[k] = gfx_gate_integer(bindings[k]);
    }
    glActiveTexture(static_cast<GLenum>(active));
    if (o.frame_units[0] != 0) glGetTextureLevelParameteriv(static_cast<GLuint>(o.frame_units[0]), 0, GL_TEXTURE_WIDTH, &o.shadow_width);
    return o;
}

inline bool renderer_gate_raster_matches(const renderer_gate_observation & o, const polymer::raster_state & r)
{
    const bool cull = r.cull != polymer::cull_mode::none;
    const bool face = !cull || o.cull_face == (r.cull == polymer::cull_mode::front ? GL_FRONT : GL_BACK);
    return o.cull == cull && face && o.blend == (r.blend == polymer::blend_mode::alpha) && o.depth_test == r.depth_test &&
           o.depth_func == static_cast<GLint>(polymer::to_gl_depth_func(r.depth_func)) && o.depth_write == r.depth_write;
}

inline bool renderer_gate_units_bound(const renderer_gate_observation & o)
{
    for (const GLint name : o.frame_units) if (name == 0) return false;
    return true;
}

// Records its bind() calls; u_color and s_sceneColor are set when the program declares them
struct renderer_gate_material : public polymer::next::base_material
{
    std::string id;
    gl_shader program;
    float4 color = {1.f, 1.f, 1.f, 1.f};
    std::shared_ptr<std::vector<renderer_gate_observation>> probe;

    gl_shader & bind(const polymer::next::draw_item &, const polymer::next::draw_context &) override
    {
        if (probe) probe->push_back(renderer_gate_observe(id));
        program.uniform("u_color", color);
        program.uniform("s_sceneColor", 21);
        return program;
    }
};

inline bool renderer_gate_no_gl_error()
{
    bool clean = true;
    for (GLenum error = glGetError(); error != GL_NO_ERROR; error = glGetError()) clean = false;
    return clean;
}

inline float4 renderer_gate_texel(const std::vector<float> & texels, const int2 & size, int x, int y)
{
    const size_t i = (static_cast<size_t>(y) * static_cast<size_t>(size.x) + static_cast<size_t>(x)) * 4;
    return float4(texels[i], texels[i + 1], texels[i + 2], texels[i + 3]);
}

inline float renderer_gate_depth_at(const std::vector<float> & depths, const int2 & size, int x, int y)
{
    return depths[static_cast<size_t>(y) * static_cast<size_t>(size.x) + static_cast<size_t>(x)];
}

// make_draw_order: queues first, then sort keys; on ties items before custom draws, then submission order (CPU only)
inline void renderer_gate_draw_order(gfx_gate_tally & tally)
{
    namespace core = polymer::next;
    gl_mesh mesh;   // never drawn
    std::array<renderer_gate_material, 3> materials;
    materials[0].queue = core::render_queue::background;
    materials[1].queue = core::render_queue::opaque;
    materials[2].queue = core::render_queue::translucent;

    core::frame_input frame;
    const std::vector<std::pair<size_t, int32_t>> items = {{2, 0}, {1, 2}, {1, 1}, {0, 9}, {1, 1}};   // (material, sort key)
    for (const std::pair<size_t, int32_t> & item : items)
    {
        frame.items.emplace_back(mesh, materials[item.first]);
        frame.items.back().sort_key = item.second;
    }
    const std::vector<std::pair<core::render_queue, int32_t>> customs = {{core::render_queue::overlay, 0}, {core::render_queue::opaque, 1}, {core::render_queue::background, -1}};
    for (const std::pair<core::render_queue, int32_t> & custom : customs)
    {
        core::custom_draw draw;
        draw.queue = custom.first;
        draw.sort_key = custom.second;
        frame.custom.push_back(draw);
    }

    const std::vector<std::pair<bool, uint32_t>> expected = {{true, 2}, {false, 3}, {false, 2}, {false, 4}, {true, 1}, {false, 1}, {false, 0}, {true, 0}};
    std::vector<std::pair<bool, uint32_t>> order;
    for (const core::draw_record & record : core::make_draw_order(frame)) order.push_back({record.custom, record.index});
    gfx_gate_check(tally, order == expected, "renderer: make_draw_order sorts by queue and key, items before custom draws on ties, then submission");
}

inline bool renderer_gate_budget_throws(const std::string & fragment)
{
    gl_shader program("#version 450\nvoid main() { gl_Position = vec4(0.0, 0.0, 0.0, 1.0); }\n", fragment);
    try { check_sampler_budget(program.handle(), "renderer gate"); }
    catch (const std::runtime_error &) { return true; }
    return false;
}

// check_sampler_budget on programs linked here: an array counts its size, units 16-22 are frame units
inline void renderer_gate_sampler_budget(gfx_gate_tally & tally)
{
    GLint max_units = 0;
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &max_units);
    const std::string seventeen = "#version 450\nuniform sampler2D s_material[17];\nout vec4 f_color;\n"
                                  "void main() { vec4 c = vec4(0.0); for (int i = 0; i < 17; ++i) c += texture(s_material[i], vec2(0.5)); f_color = c; }\n";
    const std::string sixteen_and_frame = "#version 450\nuniform sampler2D s_material[16];\n"
                                          "layout(binding = 16) uniform sampler2DArray s_16;\nlayout(binding = 17) uniform sampler2DArray s_17;\n"
                                          "layout(binding = 18) uniform samplerCube s_18;\nlayout(binding = 19) uniform samplerCube s_19;\n"
                                          "layout(binding = 20) uniform sampler2D s_20;\nlayout(binding = 21) uniform sampler2D s_21;\nlayout(binding = 22) uniform sampler2D s_22;\n"
                                          "out vec4 f_color;\nvoid main() { vec4 c = vec4(0.0); for (int i = 0; i < 16; ++i) c += texture(s_material[i], vec2(0.5));\n"
                                          "c += texture(s_16, vec3(0.5)) + texture(s_17, vec3(0.5)) + texture(s_18, vec3(1.0)) + texture(s_19, vec3(1.0));\n"
                                          "c += texture(s_20, vec2(0.5)) + texture(s_21, vec2(0.5)) + texture(s_22, vec2(0.5)); f_color = c; }\n";
    const std::string past_the_units = "#version 450\nlayout(binding = " + std::to_string(max_units) + ") uniform sampler2D s_far;\nout vec4 f_color;\n"
                                       "void main() { f_color = texture(s_far, vec2(0.5)); }\n";
    try
    {
        gfx_gate_check(tally, renderer_gate_budget_throws(seventeen), "sampler budget: 17 material samplers (one array) throw");
        gfx_gate_check(tally, !renderer_gate_budget_throws(sixteen_and_frame), "sampler budget: 16 material samplers and the 7 frame units pass");
        gfx_gate_check(tally, renderer_gate_budget_throws(past_the_units), "sampler budget: a sampler on unit GL_MAX_TEXTURE_IMAGE_UNITS throws");
    }
    catch (const std::exception & e)
    {
        gfx_gate_check(tally, false, std::string("sampler budget: ") + e.what());
    }
}

inline polymer::render_view renderer_gate_view(float aspect)
{
    polymer::render_view view;
    view.eye = float3(0.f, 0.f, 2.f);
    view.view = polymer::lookat_rh(view.eye, float3(0.f, 0.f, 0.f)).view_matrix();
    view.near_clip = 0.1f;
    view.far_clip = 10.f;
    view.projection = polymer::make_projection_matrix(1.f, aspect, view.near_clip, view.far_clip);
    return view;
}

inline void run_renderer_gate(gfx_gate_tally & tally, const std::string & asset_dir)
{
    namespace core = polymer::next;
    renderer_gate_draw_order(tally);
    renderer_gate_sampler_budget(tally);

    const float4 clear = {0.125f, 0.25f, 0.375f, 1.f};
    const float4 triangle_color = {1.f, 0.5f, 0.25f, 1.f};
    const float4 backdrop_color = {0.25f, 0.5f, 0.75f, 1.f};
    const int2 base_size = {64, 48};

    try
    {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);

        const std::string renderer_dir = asset_dir + "/shaders/renderer";
        const std::string vertex = assemble_shader_source({renderer_dir + "/renderer_vert.glsl"}, {renderer_dir}, {}).text;
        const std::string constant_fragment = "#version 450\nuniform vec4 u_color;\nout vec4 f_color;\nvoid main() { f_color = u_color; }\n";
        const std::string scene_color_fragment = "#version 450\nuniform sampler2D s_sceneColor;\nout vec4 f_color;\nvoid main() { f_color = texelFetch(s_sceneColor, ivec2(gl_FragCoord.xy), 0); }\n";

        std::shared_ptr<std::vector<renderer_gate_observation>> probe = std::make_shared<std::vector<renderer_gate_observation>>();

        // A raster other than the default, so bind() shows the material's own
        renderer_gate_material solid;
        solid.id = "solid";
        solid.program = gl_shader(vertex, constant_fragment);
        solid.color = triangle_color;
        solid.raster.cull = polymer::cull_mode::none;
        solid.raster.depth_func = polymer::depth_compare::lequal;
        solid.probe = probe;

        renderer_gate_material backdrop;
        backdrop.id = "backdrop";
        backdrop.program = gl_shader(vertex, constant_fragment);
        backdrop.color = backdrop_color;
        backdrop.probe = probe;

        // Opaque blending, so a missing copy (the black dummy) shows in the readback
        renderer_gate_material copy;
        copy.id = "copy";
        copy.program = gl_shader(vertex, scene_color_fragment);
        copy.queue = core::render_queue::translucent;
        copy.reads_scene_color = true;
        copy.raster.depth_write = false;
        copy.probe = probe;

        polymer::geometry triangle_geometry;
        triangle_geometry.vertices = {{-0.5f, -0.5f, 0.f}, {0.5f, -0.5f, 0.f}, {0.f, 0.5f, 0.f}};
        triangle_geometry.faces = {{0, 1, 2}};
        gl_mesh triangle = polymer::make_mesh_from_geometry(triangle_geometry);

        polymer::geometry quad_geometry;
        quad_geometry.vertices = {{-10.f, -10.f, -1.f}, {10.f, -10.f, -1.f}, {10.f, 10.f, -1.f}, {-10.f, 10.f, -1.f}};
        quad_geometry.faces = {{0, 1, 2}, {0, 2, 3}};
        gl_mesh quad = polymer::make_mesh_from_geometry(quad_geometry);

        core::frame_lights lights;
        core::directional_light sun;
        sun.direction = normalize(float3(0.3f, 1.f, 0.5f));
        lights.directional.push_back(sun);
        lights.points.push_back(core::point_light());
        lights.shadow_light = 0;

        // basic: the solid triangle over the clear colour, between two custom draws that record their state
        core::frame_input basic;
        basic.view = renderer_gate_view(static_cast<float>(base_size.x) / static_cast<float>(base_size.y));
        basic.clear_color = clear;
        basic.lights = lights;
        basic.items.emplace_back(triangle, solid);
        core::custom_draw early;
        early.queue = core::render_queue::background;
        early.raster.cull = polymer::cull_mode::front;
        early.raster.blend = polymer::blend_mode::alpha;
        early.raster.depth_func = polymer::depth_compare::always;
        early.raster.depth_write = false;
        early.draw = [probe](const core::draw_context &) { probe->push_back(renderer_gate_observe("early")); };
        core::custom_draw late;
        late.queue = core::render_queue::opaque;
        late.sort_key = 1;
        late.raster.cull = polymer::cull_mode::none;
        late.raster.depth_test = false;
        late.raster.depth_func = polymer::depth_compare::lequal;
        late.draw = [probe](const core::draw_context &) { probe->push_back(renderer_gate_observe("late")); };
        basic.custom = {early, late};

        // scene colour: the backdrop, then the translucent copy triangle that outputs the scene colour under it
        core::frame_input scene_color = basic;
        scene_color.items.clear();
        scene_color.custom.clear();
        scene_color.items.emplace_back(quad, backdrop);
        scene_color.items.emplace_back(triangle, copy);

        core::pbr_renderer renderer(asset_dir);
        core::renderer_settings settings;
        settings.shadow.enabled = true;
        polymer::output_target out;
        out.rect = int4(0, 0, base_size.x, base_size.y);

        bool compiled = true;
        try { renderer.render(basic, settings, out); }
        catch (const std::exception & e)
        {
            compiled = false;
            std::printf("[shader-gate] renderer: first render threw: %s\n", e.what());
        }
        gfx_gate_check(tally, compiled, "renderer: the core programs compile (first render)");
        if (!compiled) return;

        // Readback at 1x, 4x and 4x with supersample 2
        const std::array<std::pair<uint32_t, uint32_t>, 3> readback_cases = {{{1, 1}, {4, 1}, {4, 2}}};
        std::vector<float> last_readback;
        for (const std::pair<uint32_t, uint32_t> & c : readback_cases)
        {
            const std::string name = "renderer readback " + std::to_string(c.first) + "x supersample " + std::to_string(c.second);
            settings.msaa_samples = c.first;
            settings.supersample = c.second;
            renderer_gate_no_gl_error();
            const core::frame_outputs o = renderer.render(basic, settings, out);
            gfx_gate_check(tally, renderer_gate_no_gl_error(), name + ": no GL error");
            const int2 size = base_size * static_cast<int>(c.second);
            gfx_gate_check(tally, o.render_size == size && renderer.render_size(settings, out) == size && gfx_gate_texture_size(o.hdr, size.x, size.y), name + ": render size " + std::to_string(size.x) + "x" + std::to_string(size.y));
            last_readback = gfx_gate_read_color(o.hdr, size.x * size.y);
            gfx_gate_check(tally, renderer_gate_texel(last_readback, size, 0, 0) == clear, name + ": hdr corner is the clear colour");
            gfx_gate_check(tally, renderer_gate_texel(last_readback, size, size.x / 2, size.y / 2) == triangle_color, name + ": hdr centre is the triangle colour");
            gfx_gate_check(tally, gfx_gate_level_parameter(o.depth, GL_TEXTURE_INTERNAL_FORMAT) == GL_DEPTH_COMPONENT32F, name + ": depth is D32F");
            const std::vector<float> depths = gfx_gate_read_depth(o.depth, size.x * size.y);
            gfx_gate_check(tally, renderer_gate_depth_at(depths, size, size.x / 2, size.y / 2) < 1.f && renderer_gate_depth_at(depths, size, 0, 0) == 1.f, name + ": depth centre < 1, corner 1");
            gfx_gate_check(tally, o.display != 0 && gfx_gate_level_parameter(o.display, GL_TEXTURE_INTERNAL_FORMAT) == GL_RGBA32F, name + ": display is the RGBA32F post texture");
        }

        renderer.release_targets();
        {
            const core::frame_outputs o = renderer.render(basic, settings, out);
            const int2 size = base_size * 2;
            gfx_gate_check(tally, gfx_gate_read_color(o.hdr, size.x * size.y) == last_readback, "renderer: release_targets() then render(): identical readback");
        }

        out.rect = int4(0, 0, 40, 30);
        {
            const core::frame_outputs o = renderer.render(basic, settings, out);
            gfx_gate_check(tally, o.render_size == int2(80, 60) && renderer.render_size(settings, out) == int2(80, 60) && gfx_gate_texture_size(o.hdr, 80, 60), "renderer: render size follows a rect change (40x30, supersample 2: 80x60)");
        }
        out.rect = int4(0, 0, base_size.x, base_size.y);
        settings.supersample = 1;

        {
            settings.tonemap.enabled = false;
            const core::frame_outputs o = renderer.render(basic, settings, out);
            gfx_gate_check(tally, o.display == 0, "renderer: display is 0 with the tonemap pass off");
            settings.tonemap.enabled = true;
        }

        // Custom draws and bind(): sorted positions, raster applied, frame units bound
        {
            probe->clear();
            settings.msaa_samples = 1;
            renderer.render(basic, settings, out);
            std::vector<std::string> sequence;
            for (const renderer_gate_observation & o : *probe) sequence.push_back(o.id);
            gfx_gate_check(tally, sequence == std::vector<std::string>({"early", "solid", "late"}), "renderer: custom draws run once each at their sorted positions (early, solid, late)");
            if (probe->size() == 3)
            {
                gfx_gate_check(tally, renderer_gate_raster_matches((*probe)[0], early.raster), "renderer: a custom draw runs with its raster (background, cull front, blend, always)");
                gfx_gate_check(tally, renderer_gate_raster_matches((*probe)[2], late.raster), "renderer: a custom draw runs with its raster (opaque, cull none, no depth test)");
                gfx_gate_check(tally, renderer_gate_raster_matches((*probe)[1], solid.raster), "renderer: inside bind() the cull, blend and depth state are the material's raster");
                gfx_gate_check(tally, renderer_gate_units_bound((*probe)[1]), "renderer: inside bind() units 16-22 hold textures of their targets (array, array, cube, cube, 2D, 2D, 2D)");
                gfx_gate_check(tally, (*probe)[1].frame_units[0] == (*probe)[1].frame_units[1], "renderer: units 16 and 17 hold the same shadow array");
            }
        }

        // Settings across frames: msaa 4 -> 1 -> 4, shadows on -> off -> on, resolution 4096 -> 2048
        struct settings_case { uint32_t samples; bool shadows; uint32_t resolution; };
        const std::vector<settings_case> transitions = {{4, true, 4096}, {1, true, 4096}, {4, true, 4096}, {4, false, 4096}, {4, true, 4096}, {4, true, 2048}};
        for (const settings_case & c : transitions)
        {
            const std::string name = "renderer transition msaa " + std::to_string(c.samples) + (c.shadows ? " shadows on " : " shadows off ") + std::to_string(c.resolution);
            settings.msaa_samples = c.samples;
            settings.shadow.enabled = c.shadows;
            settings.shadow.resolution = c.resolution;
            probe->clear();
            renderer_gate_no_gl_error();
            const core::frame_outputs o = renderer.render(basic, settings, out);
            gfx_gate_check(tally, renderer_gate_no_gl_error(), name + ": no GL error");
            const GLint expected_width = c.shadows ? static_cast<GLint>(c.resolution) : 1;
            gfx_gate_check(tally, probe->size() == 3 && (*probe)[1].shadow_width == expected_width, name + ": unit 16 holds a " + std::to_string(expected_width) + "-wide array");
            gfx_gate_check(tally, renderer_gate_texel(gfx_gate_read_color(o.hdr, base_size.x * base_size.y), base_size, base_size.x / 2, base_size.y / 2) == triangle_color, name + ": hdr centre is the triangle colour");
        }
        settings.shadow.resolution = 2048;

        // Adversarial entry state, at 1 and 4 samples, shadows off and on, with a reads_scene_color item
        GLuint framebuffer = 0, vertex_array = 0, pack_buffer = 0, texture = 0, sampler = 0;
        glCreateFramebuffers(1, &framebuffer);
        glCreateVertexArrays(1, &vertex_array);
        glCreateBuffers(1, &pack_buffer);
        glCreateTextures(GL_TEXTURE_2D, 1, &texture);
        glCreateSamplers(1, &sampler);

        gfx_gate_snapshot_state a;
        a.draw_framebuffer = static_cast<GLint>(framebuffer);
        a.read_framebuffer = static_cast<GLint>(framebuffer);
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
        a.program_point_size = false;
        a.stencil_test = true;
        a.color_mask = {GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE};
        a.program = static_cast<GLint>(solid.program.handle());
        a.vertex_array = static_cast<GLint>(vertex_array);
        a.pack_buffer = static_cast<GLint>(pack_buffer);
        a.unit0_texture = static_cast<GLint>(texture);

        for (const uint32_t samples : {1u, 4u})
        {
            for (const bool shadows : {false, true})
            {
                const std::string name = "renderer adversarial " + std::to_string(samples) + "x shadows " + (shadows ? "on" : "off");
                settings.msaa_samples = samples;
                settings.shadow.enabled = shadows;

                gfx_gate_set_snapshot_state(a);
                for (const GLuint unit : {0u, 16u, 17u}) glBindSampler(unit, sampler);
                const core::frame_outputs o = renderer.render(scene_color, settings, out);
                gfx_gate_snapshot_matches(tally, name, a);

                bool samplers_zero = true;
                for (GLuint unit = 0; unit < 23; ++unit)
                {
                    glActiveTexture(GL_TEXTURE0 + unit);
                    if (gfx_gate_integer(GL_SAMPLER_BINDING) != 0) samplers_zero = false;
                }
                glActiveTexture(GL_TEXTURE5);
                gfx_gate_check(tally, samplers_zero, name + ": sampler 0 on units 0..22");

                gfx_gate_set_snapshot_state(gfx_gate_snapshot_state());
                glActiveTexture(GL_TEXTURE0);
                const std::vector<float> texels = gfx_gate_read_color(o.hdr, base_size.x * base_size.y);
                gfx_gate_check(tally, renderer_gate_texel(texels, base_size, base_size.x / 2, base_size.y / 2) == backdrop_color, name + ": the scene-colour copy shows the backdrop under the triangle");
                gfx_gate_check(tally, renderer_gate_texel(texels, base_size, 0, 0) == backdrop_color, name + ": the backdrop covers the corner");
            }
        }

        glDeleteSamplers(1, &sampler);
        glDeleteTextures(1, &texture);
        glDeleteBuffers(1, &pack_buffer);
        glDeleteVertexArrays(1, &vertex_array);
        glDeleteFramebuffers(1, &framebuffer);

        // Light validation throws before any GL call
        core::frame_input too_many = basic;
        too_many.lights.directional.resize(5);
        bool threw = false;
        try { renderer.render(too_many, settings, out); }
        catch (const std::invalid_argument &) { threw = true; }
        gfx_gate_check(tally, threw, "renderer: 5 directional lights throw");

        core::frame_input bad_shadow = basic;
        bad_shadow.lights.shadow_light = 1;
        threw = false;
        try { renderer.render(bad_shadow, settings, out); }
        catch (const std::invalid_argument &) { threw = true; }
        gfx_gate_check(tally, threw, "renderer: shadow_light 1 with one directional light throws");
    }
    catch (const std::exception & e)
    {
        gfx_gate_check(tally, false, std::string("renderer: ") + e.what());
    }
}

#endif // end polymer_editor_renderer_gate_hpp
