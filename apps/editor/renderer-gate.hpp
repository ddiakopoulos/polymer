#pragma once

#ifndef polymer_editor_renderer_gate_hpp
#define polymer_editor_renderer_gate_hpp

#include "polymer-engine/renderer/renderer-pbr.hpp"
#include "polymer-engine/renderer/frame-uniforms.hpp"
#include "polymer-engine/renderer/renderer-debug.hpp"
#include "polymer-engine/renderer/shadow-cascades.hpp"
#include "polymer-engine/renderer/grid-draw.hpp"
#include "polymer-engine/renderer/unlit-material.hpp"
#include "polymer-engine/scene-render.hpp"
#include "polymer-gfx-gl/gl-mesh-util.hpp"
#include "polymer-gfx-gl/gl-shader-assembly.hpp"
#include "gfx-gate.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <string>
#include <vector>

// The renderer gate (pc4-plan.md S5), run inside the shader gate on the editor's context and counted in its tally:
// pbr_renderer drawing test materials (renderer_vert.glsl + a constant or a scene-colour fragment), checked with raw
// glGet* calls and texture readbacks, plus make_draw_order, the material raster mapping and check_sampler_budget on their own. Failures print through
// gfx_gate_check. The scene: a camera at (0, 0, 2) looking
// down -z, a triangle at z = 0 over the centre pixel and no corner, a backdrop quad at z = -1 over the whole view; for the
// double-sided translucent order, a front-facing and a back-facing triangle at z = 0.25 and -0.25; for the caster pass,
// the triangle facing the sun and the same triangle wound away from it.
// renderer_gate_uniform_blocks compares renderer_bindings.glsl's blocks with frame-uniforms.hpp (pc4-plan.md S12).
// renderer_gate_shadow_bounds checks fit_shadow_bounds (X2) on the CPU.
// renderer_gate_gather checks gather_frame on the imported pc4-materials fixture.
// renderer_gate_debug_draw checks unlit_material and debug_draw (PC5) with its own renderer and scene.
// renderer_gate_lib_functions evaluates lib/color.glsl and lib/brdf.glsl (PC5) at known values.
// renderer_gate_grid checks the grid's window depth, make_grid_draw and the standalone draw's state restore (PC8).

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
    std::array<GLint, 2> shadow_samplers = {0, 0};              // the sampler objects on units 16 and 17
    GLint per_frame_buffer = 0;                                  // the buffer on uniform binding 0 (PerFrame)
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
        if (k < 2) o.shadow_samplers[k] = gfx_gate_integer(GL_SAMPLER_BINDING);
    }
    glActiveTexture(static_cast<GLenum>(active));
    if (o.frame_units[0] != 0) glGetTextureLevelParameteriv(static_cast<GLuint>(o.frame_units[0]), 0, GL_TEXTURE_WIDTH, &o.shadow_width);
    glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING, polymer::frame_uniforms::per_frame_binding, &o.per_frame_buffer);
    return o;
}

// A sampler object's min and mag filter and its wrap on S, T and R, read raw
inline bool renderer_gate_sampler_is(GLuint sampler, GLenum filter, GLenum wrap)
{
    return gfx_gate_sampler_parameter(sampler, GL_TEXTURE_MIN_FILTER) == static_cast<GLint>(filter) && gfx_gate_sampler_parameter(sampler, GL_TEXTURE_MAG_FILTER) == static_cast<GLint>(filter) &&
           gfx_gate_sampler_parameter(sampler, GL_TEXTURE_WRAP_S) == static_cast<GLint>(wrap) && gfx_gate_sampler_parameter(sampler, GL_TEXTURE_WRAP_T) == static_cast<GLint>(wrap) &&
           gfx_gate_sampler_parameter(sampler, GL_TEXTURE_WRAP_R) == static_cast<GLint>(wrap);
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
struct renderer_gate_material : public polymer::base_material
{
    std::string id;
    gl_shader program;
    float4 color = {1.f, 1.f, 1.f, 1.f};
    std::shared_ptr<std::vector<renderer_gate_observation>> probe;

    gl_shader & bind(const polymer::draw_item &, const polymer::draw_context &) override
    {
        if (probe) probe->push_back(renderer_gate_observe(id));
        program.uniform("u_color", color);
        program.uniform("s_sceneColor", 21);
        return program;
    }
};

// Writes u_scale * input + u_color (texel for texel) and records what the chain handed it
struct renderer_gate_post_pass : public polymer::post_pass
{
    gl_shader program;
    gl_vertex_array_object vao;
    float scale = 0.f;
    float4 color = {0.f, 0.f, 0.f, 1.f};
    uint32_t calls = 0;
    GLint input_format = 0;
    int2 size = {0, 0};
    float time = 0.f;
    bool output_bound = false;      // ctx.output_framebuffer is a non-zero framebuffer, bound as the draw framebuffer

    void render(const polymer::post_context & ctx) override
    {
        ++calls;
        input_format = gfx_gate_level_parameter(ctx.input, GL_TEXTURE_INTERNAL_FORMAT);
        size = ctx.size;
        time = ctx.time;
        output_bound = ctx.output_framebuffer != 0 && gfx_gate_integer(GL_DRAW_FRAMEBUFFER_BINDING) == static_cast<GLint>(ctx.output_framebuffer);
        program.bind();
        program.texture("s_input", 0, ctx.input, GL_TEXTURE_2D);
        program.uniform("u_scale", scale);
        program.uniform("u_color", color);
        polymer::draw_fullscreen_triangle(vao);
    }
};

// The sRGB OETF of lib/color.glsl's linear_to_srgb
inline float renderer_gate_srgb(float c) { return c < 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.f / 2.4f) - 0.055f; }

// Every texel's rgb within tolerance 8-bit steps of the expected colour (repeated when shorter), alpha 1
inline bool renderer_gate_display_matches(const std::vector<float> & display, const std::vector<float> & expected, float tolerance)
{
    for (size_t i = 0; i < display.size(); ++i)
    {
        const float target = (i % 4 == 3) ? 1.f : std::min(std::max(expected[i % expected.size()], 0.f), 1.f);
        if (std::abs(display[i] - target) * 255.f > tolerance) return false;
    }
    return true;
}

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

// The shadow array has exactly `layers` layers, and each holds a caster (depth < 1) inside its clear (depth 1)
inline bool renderer_gate_layers_hold_caster(GLuint array, GLint layers)
{
    if (array == 0) return false;
    GLint width = 0, height = 0, depth = 0;
    glGetTextureLevelParameteriv(array, 0, GL_TEXTURE_WIDTH, &width);
    glGetTextureLevelParameteriv(array, 0, GL_TEXTURE_HEIGHT, &height);
    glGetTextureLevelParameteriv(array, 0, GL_TEXTURE_DEPTH, &depth);
    if (depth != layers || width <= 0 || height <= 0) return false;
    const size_t layer_texels = static_cast<size_t>(width) * static_cast<size_t>(height);
    const std::vector<float> depths = gfx_gate_read_depth(array, static_cast<GLsizei>(layer_texels * static_cast<size_t>(layers)));
    for (size_t c = 0; c < static_cast<size_t>(layers); ++c)
    {
        float nearest = 1.f;
        float farthest = 0.f;
        for (size_t i = c * layer_texels; i < (c + 1) * layer_texels; ++i)
        {
            nearest = std::min(nearest, depths[i]);
            farthest = std::max(farthest, depths[i]);
        }
        if (!(nearest < 1.f && farthest == 1.f)) return false;
    }
    return true;
}

// make_draw_order: queues first, then sort keys; on ties items before custom draws, then submission order (CPU only)
inline void renderer_gate_draw_order(gfx_gate_tally & tally)
{
    gl_mesh mesh;   // never drawn
    std::array<renderer_gate_material, 3> materials;
    materials[0].queue = polymer::render_queue::background;
    materials[1].queue = polymer::render_queue::opaque;
    materials[2].queue = polymer::render_queue::translucent;

    polymer::frame_input frame;
    const std::vector<std::pair<size_t, int32_t>> items = {{2, 0}, {1, 2}, {1, 1}, {0, 9}, {1, 1}};   // (material, sort key)
    for (const std::pair<size_t, int32_t> & item : items)
    {
        frame.items.emplace_back(mesh, materials[item.first]);
        frame.items.back().sort_key = item.second;
    }
    const std::vector<std::pair<polymer::render_queue, int32_t>> customs = {{polymer::render_queue::overlay, 0}, {polymer::render_queue::opaque, 1}, {polymer::render_queue::background, -1}};
    for (const std::pair<polymer::render_queue, int32_t> & custom : customs)
    {
        polymer::custom_draw draw;
        draw.queue = custom.first;
        draw.sort_key = custom.second;
        frame.custom.push_back(draw);
    }

    const std::vector<std::pair<bool, uint32_t>> expected = {{true, 2}, {false, 3}, {false, 2}, {false, 4}, {true, 1}, {false, 1}, {false, 0}, {true, 0}};
    std::vector<std::pair<bool, uint32_t>> order;
    for (const polymer::draw_record & record : polymer::make_draw_order(frame)) order.push_back({record.custom, record.index});
    gfx_gate_check(tally, order == expected, "renderer: make_draw_order sorts by queue and key, items before custom draws on ties, then submission");
}

inline bool renderer_gate_raster_equal(const polymer::raster_state & a, const polymer::raster_state & b)
{
    return a.cull == b.cull && a.blend == b.blend && a.depth_func == b.depth_func && a.depth_test == b.depth_test && a.depth_write == b.depth_write &&
           a.wireframe == b.wireframe && a.line_width == b.line_width && a.polygon_offset == b.polygon_offset;
}

// raster_from_material_properties and sync_material_raster (pc4-plan.md S14), CPU only: the 16 rows of the mapping table,
// a blend other than "alpha", the queue, the new bubble / wireframe / default / procedural materials, and the class-owned
// flags the sync leaves alone
inline void renderer_gate_raster_mapping(gfx_gate_tally & tally)
{
    for (uint32_t row = 0; row < 16; ++row)
    {
        const bool double_sided = (row & 1) != 0;
        const bool depth_read = (row & 2) != 0;
        const bool depth_write = (row & 4) != 0;
        const std::string blend = (row & 8) != 0 ? "alpha" : "";
        polymer::raster_state expected;
        expected.cull = double_sided ? polymer::cull_mode::none : polymer::cull_mode::back;
        expected.depth_test = depth_read;
        expected.depth_write = depth_write;
        expected.blend = (row & 8) != 0 ? polymer::blend_mode::alpha : polymer::blend_mode::opaque;
        const polymer::raster_state mapped = polymer::raster_from_material_properties(double_sided, depth_read, depth_write, blend);
        gfx_gate_check(tally, renderer_gate_raster_equal(mapped, expected), "raster mapping: double_sided " + std::to_string(double_sided) + ", depth_read " + std::to_string(depth_read) +
                                                                                ", depth_write " + std::to_string(depth_write) + ", blend \"" + blend + "\"");
    }
    gfx_gate_check(tally, polymer::raster_from_material_properties(false, true, true, "additive").blend == polymer::blend_mode::opaque, "raster mapping: a blend other than \"alpha\" is opaque");

    polymer::polymer_pbr_standard pbr;
    pbr.double_sided.set(false);
    pbr.cast_shadows = false;
    pbr.blend_mode.set("alpha");
    polymer::sync_material_raster(pbr);
    const bool to_translucent = pbr.queue == polymer::render_queue::translucent && renderer_gate_raster_equal(pbr.raster, polymer::raster_from_material_properties(false, true, true, "alpha"));
    pbr.blend_mode.set("");
    polymer::sync_material_raster(pbr);
    const bool to_opaque = pbr.queue == polymer::render_queue::opaque && renderer_gate_raster_equal(pbr.raster, polymer::raster_from_material_properties(false, true, true, ""));
    gfx_gate_check(tally, to_translucent && to_opaque && !pbr.cast_shadows && !pbr.reads_scene_color, "raster sync: \"alpha\" moves a material to the translucent queue, \"\" back to opaque; cast_shadows and reads_scene_color stay");

    polymer::polymer_pbr_bubble bubble;
    polymer::sync_material_raster(bubble);
    gfx_gate_check(tally, bubble.queue == polymer::render_queue::translucent && renderer_gate_raster_equal(bubble.raster, polymer::raster_from_material_properties(true, true, false, "alpha")) &&
                   bubble.reads_scene_color && !bubble.cast_shadows, "raster sync: a new bubble is translucent, alpha, cull none and writes no depth; it keeps reads_scene_color");

    polymer::polymer_wireframe_material wireframe;
    polymer::sync_material_raster(wireframe);
    gfx_gate_check(tally, wireframe.queue == polymer::render_queue::translucent && renderer_gate_raster_equal(wireframe.raster, polymer::raster_from_material_properties(true, true, true, "alpha")),
                   "raster sync: a new wireframe material is translucent and alpha-blended");

    polymer::polymer_default_material default_material;
    polymer::polymer_procedural_material procedural;
    polymer::sync_material_raster(default_material);
    polymer::sync_material_raster(procedural);
    const polymer::raster_state two_sided_opaque = polymer::raster_from_material_properties(true, true, true, "");
    gfx_gate_check(tally, default_material.queue == polymer::render_queue::opaque && renderer_gate_raster_equal(default_material.raster, two_sided_opaque) &&
                   procedural.queue == polymer::render_queue::opaque && renderer_gate_raster_equal(procedural.raster, two_sided_opaque),
                   "raster sync: new default and procedural materials are opaque with cull none (double_sided defaults to true)");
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

// A member of a renderer_bindings.glsl block and where frame-uniforms.hpp puts it; stride 0 unless it is an array
struct renderer_gate_block_member
{
    std::string name;
    size_t offset = 0;
    GLint stride = 0;
};

// GL_UNIFORM_BLOCK_DATA_SIZE == sizeof and the block's binding, then every member's GL_UNIFORM_OFFSET == offsetof
inline void renderer_gate_block(gfx_gate_tally & tally, GLuint program, const std::string & block, uint32_t binding, size_t size, const std::vector<renderer_gate_block_member> & members)
{
    const GLuint index = glGetUniformBlockIndex(program, block.c_str());
    GLint data_size = -1;
    GLint block_binding = -1;
    if (index != GL_INVALID_INDEX)
    {
        glGetActiveUniformBlockiv(program, index, GL_UNIFORM_BLOCK_DATA_SIZE, &data_size);
        glGetActiveUniformBlockiv(program, index, GL_UNIFORM_BLOCK_BINDING, &block_binding);
    }
    gfx_gate_check(tally, data_size == static_cast<GLint>(size) && block_binding == static_cast<GLint>(binding),
                   "renderer ubo: " + block + " is " + std::to_string(data_size) + " bytes at binding " + std::to_string(block_binding) + "; sizeof " + std::to_string(size) + ", binding " + std::to_string(binding));
    for (const renderer_gate_block_member & member : members)
    {
        const GLchar * name = member.name.c_str();
        GLuint uniform = GL_INVALID_INDEX;
        glGetUniformIndices(program, 1, &name, &uniform);
        GLint offset = -1;
        GLint stride = -1;
        if (uniform != GL_INVALID_INDEX)
        {
            glGetActiveUniformsiv(program, 1, &uniform, GL_UNIFORM_OFFSET, &offset);
            glGetActiveUniformsiv(program, 1, &uniform, GL_UNIFORM_ARRAY_STRIDE, &stride);
        }
        gfx_gate_check(tally, offset == static_cast<GLint>(member.offset) && stride == member.stride,
                       "renderer ubo: " + block + " " + member.name + " at offset " + std::to_string(offset) + " stride " + std::to_string(stride) + "; offsetof " + std::to_string(member.offset) + " stride " + std::to_string(member.stride));
    }
}

// The three blocks on a program that declares them through renderer_common.glsl and references one member of each
inline void renderer_gate_uniform_blocks(gfx_gate_tally & tally, const std::string & renderer_dir)
{
    namespace u = polymer::frame_uniforms;
    try
    {
        const std::string vertex = assemble_shader_source({renderer_dir + "/renderer_common.glsl"}, {renderer_dir}, {}).text +
                                   "\nvoid main() { gl_Position = u_viewProjMatrix * u_modelMatrix * vec4(u_time); }\n";
        gl_shader program(vertex, "#version 450\nout vec4 f_color;\nvoid main() { f_color = vec4(1.0); }\n");

        std::vector<renderer_gate_block_member> frame;
        for (uint32_t k = 0; k < u::max_directional_lights; ++k)
        {
            const size_t light = offsetof(u::per_frame, directional) + k * sizeof(u::directional_light_block);
            frame.push_back({"u_directionalLights[" + std::to_string(k) + "].direction", light + offsetof(u::directional_light_block, direction), 0});
            frame.push_back({"u_directionalLights[" + std::to_string(k) + "].color", light + offsetof(u::directional_light_block, color), 0});
        }
        for (uint32_t k = 0; k < u::max_point_lights; ++k)
        {
            const size_t light = offsetof(u::per_frame, points) + k * sizeof(u::point_light_block);
            frame.push_back({"u_pointLights[" + std::to_string(k) + "].position", light + offsetof(u::point_light_block, position), 0});
            frame.push_back({"u_pointLights[" + std::to_string(k) + "].color", light + offsetof(u::point_light_block, color), 0});
        }
        frame.push_back({"u_hemisphereUp", offsetof(u::per_frame, hemisphere_up), 0});
        frame.push_back({"u_hemisphereSky", offsetof(u::per_frame, hemisphere_sky), 0});
        frame.push_back({"u_hemisphereGround", offsetof(u::per_frame, hemisphere_ground), 0});
        frame.push_back({"u_cascadesMatrix[0]", offsetof(u::per_frame, cascade_view_proj), static_cast<GLint>(sizeof(float4x4))});
        frame.push_back({"u_cascadesPlane[0]", offsetof(u::per_frame, cascade_split), static_cast<GLint>(sizeof(float4))});
        frame.push_back({"u_activeDirectionalLights", offsetof(u::per_frame, directional_count), 0});
        frame.push_back({"u_activePointLights", offsetof(u::per_frame, point_count), 0});
        frame.push_back({"u_shadowLight", offsetof(u::per_frame, shadow_light), 0});
        frame.push_back({"u_shadowFilter", offsetof(u::per_frame, shadow_filter), 0});
        frame.push_back({"u_shadowBias", offsetof(u::per_frame, shadow_bias), 0});
        frame.push_back({"u_time", offsetof(u::per_frame, time), 0});
        frame.push_back({"resolution", offsetof(u::per_frame, render_size), 0});
        frame.push_back({"invResolution", offsetof(u::per_frame, inv_render_size), 0});
        renderer_gate_block(tally, program.handle(), "PerFrame", u::per_frame_binding, sizeof(u::per_frame), frame);

        const std::vector<renderer_gate_block_member> view = {
            {"u_viewMatrix", offsetof(u::per_view, view), 0},
            {"u_projMatrix", offsetof(u::per_view, projection), 0},
            {"u_viewProjMatrix", offsetof(u::per_view, view_proj), 0},
            {"u_invViewProjMatrix", offsetof(u::per_view, inv_view_proj), 0},
            {"u_eyePos", offsetof(u::per_view, eye), 0},
            {"u_nearClip", offsetof(u::per_view, near_clip), 0},
            {"u_farClip", offsetof(u::per_view, far_clip), 0}};
        renderer_gate_block(tally, program.handle(), "PerView", u::per_view_binding, sizeof(u::per_view), view);

        const std::vector<renderer_gate_block_member> object = {
            {"u_modelMatrix", offsetof(u::per_object, model), 0},
            {"u_modelMatrixIT", offsetof(u::per_object, model_it), 0},
            {"u_modelViewMatrix", offsetof(u::per_object, model_view), 0},
            {"u_objectColor", offsetof(u::per_object, color), 0},
            {"u_receiveShadow", offsetof(u::per_object, receive_shadow), 0}};
        renderer_gate_block(tally, program.handle(), "PerObject", u::per_object_binding, sizeof(u::per_object), object);
    }
    catch (const std::exception & e)
    {
        gfx_gate_check(tally, false, std::string("renderer ubo: ") + e.what());
    }
}

// fit_shadow_bounds (X2) on the CPU, for lights along +z (the up-hint switch), +y and two slants: one layer; every corner
// of the box lands strictly inside the clip cube; the box spans 1 / 1.04 of the window on both axes (2% pad on each
// side); a point moved towards the light keeps its window position and comes nearer
inline void renderer_gate_shadow_bounds(gfx_gate_tally & tally)
{
    const polymer::aabb_3d box(float3(-3.f, 1.f, -0.5f), float3(5.f, 4.f, 2.f));
    const std::vector<float3> light_dirs = {{0.f, 0.f, 1.f}, {0.f, 1.f, 0.f}, normalize(float3(0.3f, 1.f, 0.5f)), normalize(float3(-1.f, -0.2f, 0.4f))};
    bool one_layer = true;
    bool corners_inside = true;
    bool padded = true;
    bool along_light = true;
    for (const float3 & l : light_dirs)
    {
        const polymer::shadow_cascades fit = polymer::fit_shadow_bounds(box, l);
        one_layer = one_layer && fit.shadow_matrices.size() == 1 && fit.view_matrices.size() == 1 && fit.proj_matrices.size() == 1 && fit.split_planes.size() == 1 &&
                    fit.shadow_matrices[0] == fit.proj_matrices[0] * fit.view_matrices[0];
        if (fit.shadow_matrices.size() != 1) continue;
        const float4x4 & m = fit.shadow_matrices[0];
        float2 lo(1.f, 1.f);
        float2 hi(-1.f, -1.f);
        for (int k = 0; k < 8; ++k)
        {
            const float3 corner((k & 1) ? box.max().x : box.min().x, (k & 2) ? box.max().y : box.min().y, (k & 4) ? box.max().z : box.min().z);
            const float3 ndc = polymer::transform_coord(m, corner);
            corners_inside = corners_inside && maxelem(abs(ndc)) < 1.f;
            lo = min(lo, float2(ndc.x, ndc.y));
            hi = max(hi, float2(ndc.x, ndc.y));
        }
        padded = padded && std::abs((hi.x - lo.x) - 2.f / 1.04f) < 1e-4f && std::abs((hi.y - lo.y) - 2.f / 1.04f) < 1e-4f;
        const float3 a = polymer::transform_coord(m, box.center());
        const float3 b = polymer::transform_coord(m, box.center() + l * 0.5f);
        along_light = along_light && std::abs(a.x - b.x) < 1e-5f && std::abs(a.y - b.y) < 1e-5f && b.z < a.z;
    }
    gfx_gate_check(tally, one_layer, "shadow bounds fit: one layer, its shadow matrix = projection * view");
    gfx_gate_check(tally, corners_inside, "shadow bounds fit: every corner of the box lies inside the clip cube");
    gfx_gate_check(tally, padded, "shadow bounds fit: the box spans 1 / 1.04 of the window on both axes (2% pad per side)");
    gfx_gate_check(tally, along_light, "shadow bounds fit: a point moved towards the light keeps its window position and comes nearer");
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

// The world point that renderer_gate_view projects to window (wx, wy) of a 64x48 view, at the depth of world z on the view axis
inline float3 renderer_gate_unproject(const polymer::render_view & view, float wx, float wy, float world_z)
{
    const float4x4 view_proj = view.projection * view.view;
    const float ndc_z = static_cast<float>(polymer::transform_coord(view_proj, float3(0.f, 0.f, world_z)).z);
    return polymer::transform_coord(inverse(view_proj), float3(2.f * wx / 64.f - 1.f, 2.f * wy / 48.f - 1.f, ndc_z));
}

inline bool renderer_gate_close(const float3 & a, const float3 & b, float tolerance) { return length(a - b) <= tolerance; }

// Within half an 8-bit step per channel. A colour that passes through a varying is not exact: on the RTX 5080 a constant
// varying of 1.0 reaches the fragment stage as 1 - 2^-11 (measured on lines, points and triangles; a uniform arrives exact).
inline bool renderer_gate_near(const float4 & a, const float4 & b) { return maxelem(abs(a - b)) <= 1.f / 512.f; }

inline uint32_t renderer_gate_count(const std::vector<float> & texels, const float4 & color)
{
    uint32_t n = 0;
    for (size_t i = 0; i + 3 < texels.size(); i += 4) if (renderer_gate_near(float4(texels[i], texels[i + 1], texels[i + 2], texels[i + 3]), color)) ++n;
    return n;
}

// Columns x0..x1 of window row 24 all hold the colour (renderer_gate_near)
inline bool renderer_gate_row_is(const std::vector<float> & texels, const int2 & size, int x0, int x1, const float4 & color)
{
    for (int x = x0; x <= x1; ++x) if (!renderer_gate_near(renderer_gate_texel(texels, size, x, 24), color)) return false;
    return true;
}

// unlit_material and debug_draw (PC5): the corner functions and the batch on the CPU, then readbacks at 1 sample through
// renderer_gate_view at 64x48. The backdrop quad lies at z = -1 and an occluder quad over the left half of the view at
// z = 0; the debug line runs along window row 24 (through pixel centres) at z = -0.5, between them; the point sits on the
// pixel centre (32.5, 24.5) at z = 0.5 with size 9, so it covers columns 28-36 of rows 20-28.
inline void renderer_gate_debug_draw(gfx_gate_tally & tally, const std::string & asset_dir)
{
    {
        const std::array<float3, 8> c = polymer::aabb_corners(polymer::aabb_3d(float3(1.f, 2.f, 3.f), float3(2.f, 4.f, 7.f)));
        float3 sum = {0.f, 0.f, 0.f};
        for (const float3 & p : c) sum += p;
        gfx_gate_check(tally, c[0] == float3(1.f, 2.f, 3.f) && c[1] == float3(2.f, 2.f, 3.f) && c[2] == float3(1.f, 4.f, 3.f) && c[4] == float3(1.f, 2.f, 7.f) && c[7] == float3(2.f, 4.f, 7.f),
                       "debug_draw: aabb corner i takes the max on the axes of bits 0-2 of i");
        gfx_gate_check(tally, sum / 8.f == float3(1.5f, 3.f, 5.f), "debug_draw: a box's corners centre on the bounds centre (the old draw_box drew around the origin)");
    }
    {
        // A quarter turn about z takes local +x to +y and local +y to -x
        const polymer::oriented_bounding_box box(float3(1.f, 2.f, 3.f), float3(1.f, 2.f, 3.f), polymer::make_rotation_quat_axis_angle({0.f, 0.f, 1.f}, static_cast<float>(POLYMER_PI) * 0.5f));
        const std::array<float3, 8> c = polymer::obb_corners(box);
        gfx_gate_check(tally, renderer_gate_close(c[0], float3(3.f, 1.f, 0.f), 1e-5f) && renderer_gate_close(c[7], float3(-1.f, 3.f, 6.f), 1e-5f), "debug_draw: obb corners turn with the orientation about the centre");
    }
    {
        // An eye at (1, 2, 3) looking down -z: vfov 1, aspect 2, near 0.5, far 8
        const float t = std::tan(0.5f);
        const float3 eye = {1.f, 2.f, 3.f};
        const std::array<float3, 8> c = polymer::frustum_corners(polymer::make_projection_matrix(1.f, 2.f, 0.5f, 8.f) * polymer::make_translation_matrix(-eye));
        gfx_gate_check(tally, renderer_gate_close(c[0], eye + float3(-0.5f * t * 2.f, -0.5f * t, -0.5f), 1e-4f) && renderer_gate_close(c[7], eye + float3(8.f * t * 2.f, 8.f * t, -8.f), 1e-3f),
                       "debug_draw: frustum corners 0 and 7 are the near bottom left and the far top right of the view volume");
    }

    try
    {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);

        const int2 size = {64, 48};
        const std::string renderer_dir = asset_dir + "/shaders/renderer";
        const std::string vertex = assemble_shader_source({renderer_dir + "/renderer_vert.glsl"}, {renderer_dir}, {}).text;
        const std::string constant_fragment = "#version 450\nuniform vec4 u_color;\nout vec4 f_color;\nvoid main() { f_color = u_color; }\n";
        const float4 backdrop_color = {0.25f, 0.5f, 0.75f, 1.f};
        const float4 occluder_color = {0.5f, 0.25f, 0.f, 1.f};
        const float4 line_color = {1.f, 0.5f, 0.25f, 1.f};

        renderer_gate_material backdrop;
        backdrop.id = "backdrop";
        backdrop.program = gl_shader(vertex, constant_fragment);
        backdrop.color = backdrop_color;

        renderer_gate_material occluder;
        occluder.id = "occluder";
        occluder.program = gl_shader(vertex, constant_fragment);
        occluder.color = occluder_color;

        polymer::geometry quad_geometry;
        quad_geometry.vertices = {{-10.f, -10.f, -1.f}, {10.f, -10.f, -1.f}, {10.f, 10.f, -1.f}, {-10.f, 10.f, -1.f}};
        quad_geometry.faces = {{0, 1, 2}, {0, 2, 3}};
        gl_mesh quad = polymer::make_mesh_from_geometry(quad_geometry);

        polymer::geometry half_geometry;
        half_geometry.vertices = {{-10.f, -10.f, 0.f}, {0.f, -10.f, 0.f}, {0.f, 10.f, 0.f}, {-10.f, 10.f, 0.f}};
        half_geometry.faces = {{0, 1, 2}, {0, 2, 3}};
        gl_mesh half = polymer::make_mesh_from_geometry(half_geometry);

        polymer::frame_input base;
        base.view = renderer_gate_view(static_cast<float>(size.x) / static_cast<float>(size.y));
        base.lights.shadow_light = -1;
        base.items.emplace_back(quad, backdrop);
        base.items.emplace_back(half, occluder);

        polymer::pbr_renderer renderer(asset_dir);
        polymer::renderer_settings settings;
        settings.msaa_samples = 1;
        polymer::output_target out;
        out.rect = int4(0, 0, size.x, size.y);

        polymer::debug_draw batch(asset_dir);
        const float3 left = renderer_gate_unproject(base.view, -32.f, 24.5f, -0.5f);
        const float3 right = renderer_gate_unproject(base.view, 96.f, 24.5f, -0.5f);

        polymer::frame_input empty = base;
        batch.submit(empty, true);
        gfx_gate_check(tally, empty.items.size() == base.items.size(), "debug_draw: an empty batch submits nothing");

        renderer_gate_no_gl_error();
        batch.line(left, right, line_color);
        polymer::frame_input tested = base;
        batch.submit(tested, true);
        gfx_gate_check(tally, tested.items.size() == base.items.size() + 1 && !tested.items.back().cast_shadow && tested.items.back().material.get().queue == polymer::render_queue::overlay,
                       "debug_draw: a batch submits one overlay item that casts no shadow");
        std::vector<float> texels = gfx_gate_read_color(renderer.render(tested, settings, out).hdr, size.x * size.y);
        gfx_gate_check(tally, renderer_gate_row_is(texels, size, 33, 62, line_color) && renderer_gate_row_is(texels, size, 1, 30, occluder_color),
                       "debug_draw: depth tested, the line shows over the backdrop and hides behind the occluder");

        polymer::frame_input on_top = base;
        batch.submit(on_top, false);
        texels = gfx_gate_read_color(renderer.render(on_top, settings, out).hdr, size.x * size.y);
        gfx_gate_check(tally, renderer_gate_row_is(texels, size, 1, 62, line_color), "debug_draw: on top, the line crosses the occluder");
        gfx_gate_check(tally, renderer_gate_texel(texels, size, 48, 20) == backdrop_color && renderer_gate_texel(texels, size, 16, 20) == occluder_color, "debug_draw: the line covers its own row only");

        batch.clear();
        batch.line(left, right, float4(1.f, 0.5f, 0.25f, 0.5f));
        polymer::frame_input blended = base;
        batch.submit(blended, true);
        texels = gfx_gate_read_color(renderer.render(blended, settings, out).hdr, size.x * size.y);
        gfx_gate_check(tally, renderer_gate_near(renderer_gate_texel(texels, size, 48, 24), float4(0.625f, 0.5f, 0.5f, 0.75f)), "debug_draw: the overlay blends by vertex alpha (0.5 over the backdrop)");

        batch.clear();
        std::vector<size_t> counts;
        batch.box(polymer::aabb_3d(float3(0.f, 0.f, 0.f), float3(1.f, 1.f, 1.f)), line_color);
        counts.push_back(batch.segment_count());
        batch.obb(polymer::oriented_bounding_box(), line_color);
        counts.push_back(batch.segment_count());
        batch.frustum(base.view.projection * base.view.view, line_color);
        counts.push_back(batch.segment_count());
        batch.clear();
        counts.push_back(batch.segment_count());
        gfx_gate_check(tally, counts == std::vector<size_t>({12, 24, 36, 0}), "debug_draw: box, obb and frustum append 12 segments each; clear() empties the batch");

        polymer::unlit_material points(asset_dir);
        points.point_size = 9.f;
        polymer::geometry point_geometry;
        point_geometry.vertices = {renderer_gate_unproject(base.view, 32.5f, 24.5f, 0.5f)};
        point_geometry.colors = {float4(0.25f, 0.5f, 1.f, 1.f)};
        gl_mesh point_mesh = polymer::make_mesh_from_geometry(point_geometry);
        point_mesh.set_non_indexed(GL_POINTS);
        polymer::frame_input with_point = base;
        with_point.items.emplace_back(point_mesh, points);
        with_point.items.back().color = float4(1.f, 0.5f, 0.5f, 1.f);

        const float4 point_color = {0.25f, 0.25f, 0.5f, 1.f};
        texels = gfx_gate_read_color(renderer.render(with_point, settings, out).hdr, size.x * size.y);
        gfx_gate_check(tally, renderer_gate_count(texels, point_color) == 81 && renderer_gate_near(renderer_gate_texel(texels, size, 28, 20), point_color) && renderer_gate_near(renderer_gate_texel(texels, size, 36, 28), point_color),
                       "unlit: a point of size 9 covers 9 x 9 pixels in vertex colour x item colour");

        points.vertex_color = false;
        texels = gfx_gate_read_color(renderer.render(with_point, settings, out).hdr, size.x * size.y);
        gfx_gate_check(tally, renderer_gate_count(texels, with_point.items.back().color) == 81 && renderer_gate_texel(texels, size, 32, 24) == with_point.items.back().color,
                       "unlit: vertex_color false draws the item colour, exactly");
        gfx_gate_check(tally, renderer_gate_no_gl_error(), "debug_draw and unlit: no GL error");
    }
    catch (const std::exception & e)
    {
        gfx_gate_check(tally, false, std::string("debug_draw: ") + e.what());
    }
}

// Within 2e-3 relative, with a floor for values near zero
inline bool renderer_gate_relative(float got, float expected) { return std::abs(got - expected) <= 2e-3f * std::max(std::abs(expected), 0.01f); }

// lib/color.glsl and lib/brdf.glsl on their own (no renderer_common.glsl: include-only files may not lean on its macros),
// in a material whose fragment writes function values over the whole 64x48 view, column x % 4 choosing the set; read
// back from the RGBA16F hdr target (11-bit mantissa) against closed forms
inline void renderer_gate_lib_functions(gfx_gate_tally & tally, const std::string & asset_dir)
{
    try
    {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);

        const int2 size = {64, 48};
        const std::string shader_dir = asset_dir + "/shaders";
        const std::string renderer_dir = shader_dir + "/renderer";
        const std::string vertex = assemble_shader_source({renderer_dir + "/renderer_vert.glsl"}, {renderer_dir}, {}).text;
        const std::string fragment = "#version 450\n" + read_shader_source_file(shader_dir + "/lib/color.glsl") + read_shader_source_file(shader_dir + "/lib/brdf.glsl") +
            "out vec4 f_color;\n"
            "void main()\n"
            "{\n"
            "    int k = int(gl_FragCoord.x) % 4;\n"
            "    if (k == 0) f_color = vec4(srgb_to_linear(vec3(0.5, 0.04, 1.0)), 1.0);\n"
            "    else if (k == 1) f_color = vec4(linear_to_srgb(srgb_to_linear(vec3(0.2, 0.6, 0.9))), 1.0);\n"
            "    else if (k == 2) f_color = vec4(distribution_ggx(1.0, 0.5), distribution_ggx(0.8, 0.5), distribution_ggx(0.8, 0.5, vec3(0.0, 0.0, 1.0), vec3(0.6, 0.0, 0.8)), 1.0);\n"
            "    else f_color = vec4(visibility_smith_ggx_correlated(1.0, 1.0, 0.5), fresnel_schlick(0.04, 1.0, 0.5), visibility_kelemen(0.5), 1.0);\n"
            "}\n";

        renderer_gate_material values;
        values.id = "lib-functions";
        values.program = gl_shader(vertex, fragment);

        polymer::geometry quad_geometry;
        quad_geometry.vertices = {{-10.f, -10.f, -1.f}, {10.f, -10.f, -1.f}, {10.f, 10.f, -1.f}, {-10.f, 10.f, -1.f}};
        quad_geometry.faces = {{0, 1, 2}, {0, 2, 3}};
        gl_mesh quad = polymer::make_mesh_from_geometry(quad_geometry);

        polymer::frame_input frame;
        frame.view = renderer_gate_view(static_cast<float>(size.x) / static_cast<float>(size.y));
        frame.lights.shadow_light = -1;
        frame.items.emplace_back(quad, values);

        polymer::pbr_renderer renderer(asset_dir);
        polymer::renderer_settings settings;
        settings.msaa_samples = 1;
        polymer::output_target out;
        out.rect = int4(0, 0, size.x, size.y);
        const std::vector<float> texels = gfx_gate_read_color(renderer.render(frame, settings, out).hdr, size.x * size.y);

        const float4 color = renderer_gate_texel(texels, size, 32, 24);
        const float4 roundtrip = renderer_gate_texel(texels, size, 33, 24);
        const float4 ggx = renderer_gate_texel(texels, size, 34, 24);
        const float4 terms = renderer_gate_texel(texels, size, 35, 24);
        const float pi = static_cast<float>(POLYMER_PI);

        // ((0.5 + 0.055) / 1.055)^2.4 = 0.21404 (the 2.2 exponent gave 0.2482); 0.04 is on the linear segment, 0.04 / 12.92
        gfx_gate_check(tally, renderer_gate_relative(color.x, std::pow(0.555f / 1.055f, 2.4f)) && renderer_gate_relative(color.y, 0.04f / 12.92f) && renderer_gate_relative(color.z, 1.f) &&
                       renderer_gate_relative(roundtrip.x, 0.2f) && renderer_gate_relative(roundtrip.y, 0.6f) && renderer_gate_relative(roundtrip.z, 0.9f),
                       "lib/color.glsl: srgb_to_linear is the exact sRGB curve (exponent 2.4, linear below 0.04045) and linear_to_srgb inverts it");
        // alpha 0.5: D(1) = 1 / (pi alpha^2) = 4 / pi; D(0.8) = 0.25 / (pi 0.52^2) in both forms; Smith at NdotV = NdotL = 1 is
        // 1/4; Schlick at cos 0.5 is 0.04 + 0.96 / 32; Kelemen at LdotH 0.5 is 1
        const float d_08 = 0.25f / (pi * 0.52f * 0.52f);
        gfx_gate_check(tally, renderer_gate_relative(ggx.x, 4.f / pi) && renderer_gate_relative(ggx.y, d_08) && renderer_gate_relative(ggx.z, d_08) && renderer_gate_relative(terms.x, 0.25f) && renderer_gate_relative(terms.y, 0.07f) && renderer_gate_relative(terms.z, 1.f),
                       "lib/brdf.glsl: GGX (both forms), Smith-GGX, Schlick and Kelemen at known values, without renderer_common.glsl");
    }
    catch (const std::exception & e)
    {
        gfx_gate_check(tally, false, std::string("lib functions: ") + e.what());
    }
}

// gl_renderable_grid and make_grid_draw (PC8), through renderer_gate_view at 64x48 and 1 sample: the grid on the xy plane
// (z = 0) faces the camera at distance 2, so its x axis (red, alpha about 0.6 at full opacity) runs along window row 24.
// An occluder over the left half of the view 0.02 in front of the plane must hide the grid (the old NDC depth, 0.919
// against the occluder's window depth 0.959, did not); 0.02 behind it, the axis shows over it.
inline void renderer_gate_grid(gfx_gate_tally & tally, const std::string & asset_dir)
{
    try
    {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);

        const int2 size = {64, 48};
        const std::string renderer_dir = asset_dir + "/shaders/renderer";
        const std::string vertex = assemble_shader_source({renderer_dir + "/renderer_vert.glsl"}, {renderer_dir}, {}).text;
        const std::string constant_fragment = "#version 450\nuniform vec4 u_color;\nout vec4 f_color;\nvoid main() { f_color = u_color; }\n";
        const float4 occluder_color = {0.5f, 0.25f, 0.f, 1.f};
        const float4 clear_color = {0.f, 0.f, 0.f, 1.f};

        renderer_gate_material occluder;
        occluder.id = "grid-occluder";
        occluder.program = gl_shader(vertex, constant_fragment);
        occluder.color = occluder_color;

        polymer::geometry front_geometry;
        front_geometry.vertices = {{-10.f, -10.f, 0.02f}, {0.f, -10.f, 0.02f}, {0.f, 10.f, 0.02f}, {-10.f, 10.f, 0.02f}};
        front_geometry.faces = {{0, 1, 2}, {0, 2, 3}};
        gl_mesh front = polymer::make_mesh_from_geometry(front_geometry);

        polymer::geometry behind_geometry = front_geometry;
        for (float3 & v : behind_geometry.vertices) v.z = -0.02f;
        gl_mesh behind = polymer::make_mesh_from_geometry(behind_geometry);

        polymer::gl_renderable_grid grid;
        const polymer::custom_draw grid_draw = polymer::make_grid_draw(grid, polymer::grid_plane::xy, 1.f, 1.f);
        gfx_gate_check(tally, grid_draw.queue == polymer::render_queue::translucent && grid_draw.sort_key == std::numeric_limits<int32_t>::min() && grid_draw.raster.blend == polymer::blend_mode::alpha &&
                       grid_draw.raster.depth_test && !grid_draw.raster.depth_write && grid_draw.raster.cull == polymer::cull_mode::none,
                       "grid: make_grid_draw is the first translucent draw, alpha blended, depth tested without depth writes, no cull");

        polymer::frame_input frame;
        frame.view = renderer_gate_view(static_cast<float>(size.x) / static_cast<float>(size.y));
        frame.lights.shadow_light = -1;
        frame.clear_color = clear_color;
        frame.custom.push_back(grid_draw);

        polymer::pbr_renderer renderer(asset_dir);
        polymer::renderer_settings settings;
        settings.msaa_samples = 1;
        polymer::output_target out;
        out.rect = int4(0, 0, size.x, size.y);

        polymer::frame_input in_front = frame;
        in_front.items.emplace_back(front, occluder);
        std::vector<float> texels = gfx_gate_read_color(renderer.render(in_front, settings, out).hdr, size.x * size.y);
        bool hidden = true;
        for (int y = 0; y < size.y; ++y) for (int x = 0; x <= 30; ++x) if (renderer_gate_texel(texels, size, x, y) != occluder_color) hidden = false;
        gfx_gate_check(tally, hidden && renderer_gate_texel(texels, size, 48, 24) != clear_color, "grid: window depth, an occluder 0.02 in front of the plane hides the grid, which shows beside it");

        polymer::frame_input in_behind = frame;
        in_behind.items.emplace_back(behind, occluder);
        texels = gfx_gate_read_color(renderer.render(in_behind, settings, out).hdr, size.x * size.y);
        gfx_gate_check(tally, renderer_gate_texel(texels, size, 16, 24) != occluder_color, "grid: an occluder 0.02 behind the plane shows the axis over it");

        // The standalone draw into a target of its own, from a deliberately odd blend state, a depth mask on, a program and a VAO
        const polymer::gl_state_snapshot saved = polymer::capture_gl_state();
        polymer::gl_render_target target;
        target.ensure(size, 1, {GL_RGBA16F}, GL_DEPTH_COMPONENT32F);
        const float transparent[4] = {0.f, 0.f, 0.f, 0.f};
        const float depth_one = 1.f;
        glBindFramebuffer(GL_FRAMEBUFFER, target.framebuffer());
        glViewport(0, 0, size.x, size.y);
        gfx_gate_write_everything();
        glClearNamedFramebufferfv(target.framebuffer(), GL_COLOR, 0, transparent);
        glClearNamedFramebufferfv(target.framebuffer(), GL_DEPTH, 0, &depth_one);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glDisable(GL_CULL_FACE);
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        glDisable(GL_BLEND);
        glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_DST_ALPHA);
        glBlendEquationSeparate(GL_FUNC_REVERSE_SUBTRACT, GL_MAX);
        gl_vertex_array_object probe_vao;
        const GLuint probe_vertex_array = probe_vao;
        glUseProgram(occluder.program.handle());
        glBindVertexArray(probe_vertex_array);
        renderer_gate_no_gl_error();

        grid.draw(frame.view.view, frame.view.projection, frame.view.eye, polymer::grid_plane::xy, 1.f, 1.f);

        GLboolean depth_write = GL_FALSE;
        glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_write);
        const bool restored = glIsEnabled(GL_BLEND) == GL_FALSE && gfx_gate_integer(GL_BLEND_SRC_RGB) == GL_ONE && gfx_gate_integer(GL_BLEND_DST_RGB) == GL_ONE &&
                              gfx_gate_integer(GL_BLEND_SRC_ALPHA) == GL_ZERO && gfx_gate_integer(GL_BLEND_DST_ALPHA) == GL_DST_ALPHA &&
                              gfx_gate_integer(GL_BLEND_EQUATION_RGB) == GL_FUNC_REVERSE_SUBTRACT && gfx_gate_integer(GL_BLEND_EQUATION_ALPHA) == GL_MAX && depth_write == GL_TRUE &&
                              gfx_gate_integer(GL_CURRENT_PROGRAM) == static_cast<GLint>(occluder.program.handle()) && gfx_gate_integer(GL_VERTEX_ARRAY_BINDING) == static_cast<GLint>(probe_vertex_array);
        gfx_gate_check(tally, restored, "grid: draw() restores the caller's blend enable, functions, equations, depth mask, program and vertex array");

        // The red axis (1, 0.2, 0.2) at alpha a over the transparent clear: blended, red = a < 1 and alpha = a^2 (unblended: red 1, alpha a)
        const float4 axis = renderer_gate_texel(gfx_gate_read_color(target.color(), size.x * size.y), size, 48, 24);
        const std::vector<float> depths = gfx_gate_read_depth(target.depth(), size.x * size.y);
        gfx_gate_check(tally, axis.x > 0.1f && axis.x < 0.99f && std::abs(axis.w - axis.x * axis.x) < 0.01f && std::all_of(depths.begin(), depths.end(), [](float d) { return d == 1.f; }),
                       "grid: draw() blends (SRC_ALPHA, ONE_MINUS_SRC_ALPHA) and writes no depth");
        gfx_gate_check(tally, renderer_gate_no_gl_error(), "grid: no GL error");

        polymer::restore_gl_state(saved, 0);
    }
    catch (const std::exception & e)
    {
        gfx_gate_check(tally, false, std::string("grid: ") + e.what());
    }
}

inline void run_renderer_gate(gfx_gate_tally & tally, const std::string & asset_dir)
{
    renderer_gate_draw_order(tally);
    renderer_gate_raster_mapping(tally);
    renderer_gate_sampler_budget(tally);
    renderer_gate_uniform_blocks(tally, asset_dir + "/shaders/renderer");
    renderer_gate_shadow_bounds(tally);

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
        copy.queue = polymer::render_queue::translucent;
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

        polymer::frame_lights lights;
        polymer::directional_light sun;
        sun.direction = normalize(float3(0.3f, 1.f, 0.5f));
        lights.directional.push_back(sun);
        lights.points.push_back(polymer::point_light());
        lights.shadow_light = 0;

        // basic: the solid triangle over the clear colour, between two custom draws that record their state
        polymer::frame_input basic;
        basic.view = renderer_gate_view(static_cast<float>(base_size.x) / static_cast<float>(base_size.y));
        basic.clear_color = clear;
        basic.lights = lights;
        basic.items.emplace_back(triangle, solid);
        polymer::custom_draw early;
        early.queue = polymer::render_queue::background;
        early.raster.cull = polymer::cull_mode::front;
        early.raster.blend = polymer::blend_mode::alpha;
        early.raster.depth_func = polymer::depth_compare::always;
        early.raster.depth_write = false;
        early.draw = [probe](const polymer::draw_context &) { probe->push_back(renderer_gate_observe("early")); };
        polymer::custom_draw late;
        late.queue = polymer::render_queue::opaque;
        late.sort_key = 1;
        late.raster.cull = polymer::cull_mode::none;
        late.raster.depth_test = false;
        late.raster.depth_func = polymer::depth_compare::lequal;
        late.draw = [probe](const polymer::draw_context &) { probe->push_back(renderer_gate_observe("late")); };
        basic.custom = {early, late};

        // scene colour: the backdrop, then the translucent copy triangle that outputs the scene colour under it
        polymer::frame_input scene_color = basic;
        scene_color.items.clear();
        scene_color.custom.clear();
        scene_color.items.emplace_back(quad, backdrop);
        scene_color.items.emplace_back(triangle, copy);

        polymer::pbr_renderer renderer(asset_dir);
        polymer::renderer_settings settings;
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
            const polymer::frame_outputs o = renderer.render(basic, settings, out);
            gfx_gate_check(tally, renderer_gate_no_gl_error(), name + ": no GL error");
            const int2 size = base_size * static_cast<int>(c.second);
            gfx_gate_check(tally, o.render_size == size && renderer.render_size(settings, out) == size && gfx_gate_texture_size(o.hdr, size.x, size.y), name + ": render size " + std::to_string(size.x) + "x" + std::to_string(size.y));
            last_readback = gfx_gate_read_color(o.hdr, size.x * size.y);
            gfx_gate_check(tally, renderer_gate_texel(last_readback, size, 0, 0) == clear, name + ": hdr corner is the clear colour");
            gfx_gate_check(tally, renderer_gate_texel(last_readback, size, size.x / 2, size.y / 2) == triangle_color, name + ": hdr centre is the triangle colour");
            gfx_gate_check(tally, gfx_gate_level_parameter(o.depth, GL_TEXTURE_INTERNAL_FORMAT) == GL_DEPTH_COMPONENT32F, name + ": depth is D32F");
            const std::vector<float> depths = gfx_gate_read_depth(o.depth, size.x * size.y);
            gfx_gate_check(tally, renderer_gate_depth_at(depths, size, size.x / 2, size.y / 2) < 1.f && renderer_gate_depth_at(depths, size, 0, 0) == 1.f, name + ": depth centre < 1, corner 1");
            gfx_gate_check(tally, o.display != 0 && gfx_gate_level_parameter(o.display, GL_TEXTURE_INTERNAL_FORMAT) == GL_RGBA8 && gfx_gate_texture_size(o.display, size.x, size.y), name + ": display is RGBA8 at render size");
        }

        renderer.release_targets();
        {
            const polymer::frame_outputs o = renderer.render(basic, settings, out);
            const int2 size = base_size * 2;
            gfx_gate_check(tally, gfx_gate_read_color(o.hdr, size.x * size.y) == last_readback, "renderer: release_targets() then render(): identical readback");
        }

        out.rect = int4(0, 0, 40, 30);
        {
            const polymer::frame_outputs o = renderer.render(basic, settings, out);
            gfx_gate_check(tally, o.render_size == int2(80, 60) && renderer.render_size(settings, out) == int2(80, 60) && gfx_gate_texture_size(o.hdr, 80, 60), "renderer: render size follows a rect change (40x30, supersample 2: 80x60)");
        }
        out.rect = int4(0, 0, base_size.x, base_size.y);
        settings.supersample = 1;

        // The post chain inside render(): the display transform, HDR and display passes, the present into out.rect
        {
            const GLsizei texels = base_size.x * base_size.y;
            settings.display.dither = false;

            settings.display.op = polymer::tonemap_operator::passthrough;
            polymer::frame_outputs o = renderer.render(basic, settings, out);
            const std::vector<float> hdr = gfx_gate_read_color(o.hdr, texels);
            const std::vector<float> passthrough = gfx_gate_read_color(o.display, texels);
            gfx_gate_check(tally, renderer_gate_display_matches(passthrough, hdr, 0.501f), "renderer post: passthrough without dither is the hdr colour in 8 bits");

            settings.display.op = polymer::tonemap_operator::linear;
            o = renderer.render(basic, settings, out);
            std::vector<float> encoded = hdr;
            for (float & c : encoded) c = renderer_gate_srgb(c);
            gfx_gate_check(tally, renderer_gate_display_matches(gfx_gate_read_color(o.display, texels), encoded, 0.6f), "renderer post: linear without dither is the sRGB OETF of the hdr colour");

            settings.display.op = polymer::tonemap_operator::passthrough;
            settings.display.exposure_ev = 1.f;
            o = renderer.render(basic, settings, out);
            std::vector<float> doubled = hdr;
            for (float & c : doubled) c *= 2.f;
            gfx_gate_check(tally, renderer_gate_display_matches(gfx_gate_read_color(o.display, texels), doubled, 0.501f), "renderer post: exposure_ev 1 doubles the colour before the curve");
            settings.display.exposure_ev = 0.f;

            settings.display.dither = true;
            o = renderer.render(basic, settings, out);
            const std::vector<float> dithered = gfx_gate_read_color(o.display, texels);
            gfx_gate_check(tally, renderer_gate_display_matches(dithered, hdr, 1.001f) && dithered != passthrough, "renderer post: the dither moves texels by at most one 8-bit step");
            settings.display.dither = false;

            // Passes write u_scale * input + u_color; the time is the frame's
            const std::string fullscreen_vertex = assemble_shader_source({asset_dir + "/shaders/fullscreen_vert.glsl"}, {}, {}).text;
            const std::string pass_fragment = "#version 450\nuniform sampler2D s_input;\nuniform float u_scale;\nuniform vec4 u_color;\nout vec4 f_color;\n"
                                              "void main() { f_color = u_scale * texelFetch(s_input, ivec2(gl_FragCoord.xy), 0) + u_color; }\n";
            std::array<std::shared_ptr<renderer_gate_post_pass>, 4> passes;
            for (std::shared_ptr<renderer_gate_post_pass> & p : passes)
            {
                p = std::make_shared<renderer_gate_post_pass>();
                p->program = gl_shader(fullscreen_vertex, pass_fragment);
            }
            passes[0]->color = float4(4.f, 0.5f, 0.25f, 1.f);          // HDR: a constant beyond 1
            passes[1]->scale = 0.125f;                                  // HDR: scales the first
            passes[1]->color = float4(0.f, 0.f, 0.f, 0.f);
            passes[2]->color = float4(204.f, 102.f, 68.f, 255.f) / 255.f;   // display: a constant, even 8-bit steps
            passes[3]->scale = 0.5f;                                    // display: halves the second
            passes[3]->color = float4(0.f, 0.f, 0.f, 0.5f);

            polymer::frame_input timed = basic;
            timed.time = 3.5f;
            settings.hdr_passes = {passes[0], passes[1]};
            o = renderer.render(timed, settings, out);
            const bool hdr_contexts = passes[0]->calls == 1 && passes[1]->calls == 1 && passes[0]->input_format == GL_RGBA16F && passes[1]->input_format == GL_RGBA16F &&
                                      passes[0]->size == base_size && passes[0]->time == 3.5f && passes[0]->output_bound && passes[1]->output_bound;
            gfx_gate_check(tally, hdr_contexts, "renderer post: each HDR pass runs once on an RGBA16F input at render size, into its bound output, at the frame's time");
            gfx_gate_check(tally, renderer_gate_display_matches(gfx_gate_read_color(o.display, texels), std::vector<float>{0.5f, 0.0625f, 0.03125f, 1.f}, 0.501f) &&
                           gfx_gate_all_equal(gfx_gate_read_color(o.hdr, texels), hdr),
                           "renderer post: two HDR passes chain into the transform; hdr stays the resolved scene");

            settings.display_passes = {passes[2], passes[3]};
            passes[0]->enabled = false;
            o = renderer.render(timed, settings, out);
            const bool display_contexts = passes[0]->calls == 1 && passes[2]->calls == 1 && passes[3]->calls == 1 && passes[2]->input_format == GL_RGBA8 && passes[3]->input_format == GL_RGBA8 &&
                                          passes[2]->output_bound && passes[3]->output_bound;
            gfx_gate_check(tally, display_contexts, "renderer post: a disabled pass is skipped; each display pass runs once on an RGBA8 input into its bound output");
            gfx_gate_check(tally, renderer_gate_display_matches(gfx_gate_read_color(o.display, texels), std::vector<float>{102.f / 255.f, 51.f / 255.f, 34.f / 255.f, 1.f}, 0.501f),
                           "renderer post: two display passes chain after the transform into the display output");
            settings.hdr_passes.clear();
            settings.display_passes.clear();

            // Present into a rect of a target pre-filled with a marker: texel for texel at 1x, bilinear at supersample 2, nothing else written
            polymer::gl_render_target presented;
            presented.ensure(int2(80, 60), 1, {GL_RGBA8}, 0);
            const float4 marker = {0.f, 1.f, 0.f, 1.f};
            const polymer::output_target inset{presented.framebuffer(), int4(8, 4, base_size.x, base_size.y)};
            for (const uint32_t supersample : {1u, 2u})
            {
                const std::string name = "renderer present supersample " + std::to_string(supersample);
                glClearNamedFramebufferfv(presented.framebuffer(), GL_COLOR, 0, marker.data());
                settings.supersample = supersample;
                o = renderer.render(basic, settings, inset);
                const int2 size = base_size * static_cast<int>(supersample);
                const std::vector<float> display = gfx_gate_read_color(o.display, size.x * size.y);
                const std::vector<float> target = gfx_gate_read_color(presented.color(), 80 * 60);
                const int2 target_size = {80, 60};
                gfx_gate_check(tally, renderer_gate_texel(target, target_size, 8, 4) == renderer_gate_texel(display, size, 0, 0) &&
                               renderer_gate_texel(target, target_size, 8 + base_size.x / 2, 4 + base_size.y / 2) == renderer_gate_texel(display, size, size.x / 2, size.y / 2),
                               name + ": the rect shows the display texture (corner and centre)");
                gfx_gate_check(tally, renderer_gate_texel(target, target_size, 7, 4) == marker && renderer_gate_texel(target, target_size, 8, 3) == marker &&
                               renderer_gate_texel(target, target_size, 8 + base_size.x, 4 + base_size.y) == marker, name + ": nothing outside the rect is written");
            }
            settings.supersample = 1;
            settings.display = polymer::display_transform();
        }

        // Custom draws and bind(): sorted positions, raster applied, frame units and samplers bound, the shadow settings uploaded
        std::array<GLint, 2> frame_samplers = {0, 0};
        {
            probe->clear();
            settings.msaa_samples = 1;
            settings.shadow.filter = polymer::shadow_filter::hard;
            settings.shadow.bias = 0.00125f;
            renderer.render(basic, settings, out);
            settings.shadow.filter = polymer::shadow_filter::pcf3x3;
            settings.shadow.bias = 0.0005f;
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

                frame_samplers = (*probe)[1].shadow_samplers;
                const GLuint compare = static_cast<GLuint>(frame_samplers[0]);
                const GLuint raw = static_cast<GLuint>(frame_samplers[1]);
                std::vector<float> border(4, 0.f);
                if (compare != 0) glGetSamplerParameterfv(compare, GL_TEXTURE_BORDER_COLOR, border.data());
                gfx_gate_check(tally, compare != 0 && gfx_gate_sampler_parameter(compare, GL_TEXTURE_COMPARE_MODE) == GL_COMPARE_REF_TO_TEXTURE && gfx_gate_sampler_parameter(compare, GL_TEXTURE_COMPARE_FUNC) == GL_LEQUAL &&
                               renderer_gate_sampler_is(compare, GL_LINEAR, GL_CLAMP_TO_BORDER) && gfx_gate_all_equal(border, {1.f}),
                               "renderer: inside bind() unit 16's sampler compares (REF_TO_TEXTURE, LEQUAL), LINEAR, CLAMP_TO_BORDER, border 1");
                gfx_gate_check(tally, raw != 0 && gfx_gate_sampler_parameter(raw, GL_TEXTURE_COMPARE_MODE) == GL_NONE && renderer_gate_sampler_is(raw, GL_NEAREST, GL_CLAMP_TO_EDGE),
                               "renderer: inside bind() unit 17's sampler is NEAREST, CLAMP_TO_EDGE, no compare");
                // Read once, after render(): only render() writes the buffer, and a readback per bind() floods the debug log (id 131186)
                polymer::frame_uniforms::per_frame frame_block = {};
                const GLuint per_frame = static_cast<GLuint>((*probe)[1].per_frame_buffer);
                if (per_frame != 0) glGetNamedBufferSubData(per_frame, 0, sizeof(frame_block), &frame_block);
                gfx_gate_check(tally, per_frame != 0 && frame_block.shadow_filter == static_cast<int32_t>(polymer::shadow_filter::hard) && frame_block.shadow_bias == 0.00125f,
                               "renderer: inside bind() PerFrame holds the settings' shadow filter and bias (hard, 0.00125)");
            }
        }

        // A double-sided translucent item: its front-facing triangle (z = 0.25) is listed before its back-facing one (z = -0.25)
        {
            const std::string sided_fragment = "#version 450\nout vec4 f_color;\nvoid main() { f_color = gl_FrontFacing ? vec4(1.0, 0.0, 0.0, 0.5) : vec4(0.0, 1.0, 0.0, 0.5); }\n";
            renderer_gate_material sided;
            sided.id = "sided";
            sided.program = gl_shader(vertex, sided_fragment);
            sided.queue = polymer::render_queue::translucent;
            sided.raster.cull = polymer::cull_mode::none;
            sided.raster.blend = polymer::blend_mode::alpha;
            sided.raster.depth_write = false;
            sided.probe = probe;

            polymer::geometry sided_geometry;
            sided_geometry.vertices = {{-0.5f, -0.5f, 0.25f}, {0.5f, -0.5f, 0.25f}, {0.f, 0.5f, 0.25f}, {-0.5f, -0.5f, -0.25f}, {0.5f, -0.5f, -0.25f}, {0.f, 0.5f, -0.25f}};
            sided_geometry.faces = {{0, 1, 2}, {3, 5, 4}};
            gl_mesh sided_mesh = polymer::make_mesh_from_geometry(sided_geometry);

            polymer::frame_input two_sided = basic;
            two_sided.items.clear();
            two_sided.custom.clear();
            two_sided.items.emplace_back(sided_mesh, sided);

            probe->clear();
            const polymer::frame_outputs o = renderer.render(two_sided, settings, out);
            gfx_gate_check(tally, probe->size() == 1 && (*probe)[0].id == "sided" && renderer_gate_raster_matches((*probe)[0], sided.raster),
                           "renderer: a double-sided translucent item binds once, inside bind() its raster culls nothing");
            // Back faces then front faces: 0.5 front + 0.25 back + 0.25 clear; one draw in index order would give 0.5 back + 0.25 front + 0.25 clear
            const float4 front_over_back = float4(1.f, 0.f, 0.f, 0.5f) * 0.5f + float4(0.f, 1.f, 0.f, 0.5f) * 0.25f + clear * 0.25f;
            gfx_gate_check(tally, renderer_gate_texel(gfx_gate_read_color(o.hdr, base_size.x * base_size.y), base_size, base_size.x / 2, base_size.y / 2) == front_over_back,
                           "renderer: a double-sided translucent item draws its back faces, then its front faces");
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
            const polymer::frame_outputs o = renderer.render(basic, settings, out);
            gfx_gate_check(tally, renderer_gate_no_gl_error(), name + ": no GL error");
            const GLint expected_width = c.shadows ? static_cast<GLint>(c.resolution) : 1;
            gfx_gate_check(tally, probe->size() == 3 && (*probe)[1].shadow_width == expected_width && frame_samplers[0] != 0 && (*probe)[1].shadow_samplers == frame_samplers,
                           name + ": unit 16 holds a " + std::to_string(expected_width) + "-wide array, units 16 and 17 the shadow samplers");
            gfx_gate_check(tally, renderer_gate_texel(gfx_gate_read_color(o.hdr, base_size.x * base_size.y), base_size, base_size.x / 2, base_size.y / 2) == triangle_color, name + ": hdr centre is the triangle colour");
        }
        settings.shadow.resolution = 2048;

        // The caster pass draws each cascade layer in turn (PC6) with cull none (X2), so the triangle facing the sun (basic)
        // and the one wound away from it both cast; each lies inside both cascades of renderer_gate_view, each layer
        // cleared to 1 around it.
        polymer::geometry away_geometry = triangle_geometry;
        away_geometry.faces = {{0, 2, 1}};
        gl_mesh away = polymer::make_mesh_from_geometry(away_geometry);
        polymer::frame_input caster = basic;
        caster.items.clear();
        caster.items.emplace_back(away, solid);
        const polymer::shadow_settings saved_shadow = settings.shadow;
        settings.shadow.enabled = true;
        settings.shadow.resolution = 256;
        const std::vector<std::reference_wrapper<const polymer::frame_input>> windings = {basic, caster};
        const std::vector<std::string> winding_names = {"facing the sun", "wound away from the sun"};
        for (size_t k = 0; k < windings.size(); ++k)
        {
            probe->clear();
            renderer.render(windings[k].get(), settings, out);
            const GLuint array = probe->size() == 3 ? static_cast<GLuint>((*probe)[1].frame_units[0]) : 0;
            gfx_gate_check(tally, renderer_gate_layers_hold_caster(array, static_cast<GLint>(polymer::frame_uniforms::num_cascades)),
                           "renderer shadow: the triangle " + winding_names[k] + " casts into every cascade layer (depth < 1) inside its clear (depth 1)");
        }

        // The cascades span the view's near clip to the shadow distance, clamped to the far clip (renderer_gate_view: 0.1, 10)
        struct distance_case { float distance; float last_split; std::string name; };
        const std::vector<distance_case> distances = {{3.f, 3.f, "renderer shadow: distance 3 ends the last cascade at 3"},
                                                      {50.f, 10.f, "renderer shadow: distance 50 ends the last cascade at the far clip, 10"}};
        for (const distance_case & d : distances)
        {
            settings.shadow.distance = d.distance;
            probe->clear();
            renderer.render(caster, settings, out);
            polymer::frame_uniforms::per_frame frame_block = {};
            const GLuint per_frame = probe->size() == 3 ? static_cast<GLuint>((*probe)[1].per_frame_buffer) : 0;
            if (per_frame != 0) glGetNamedBufferSubData(per_frame, 0, sizeof(frame_block), &frame_block);
            gfx_gate_check(tally, per_frame != 0 && frame_block.cascade_split[0].x == 0.1f && frame_block.cascade_split[polymer::frame_uniforms::num_cascades - 1].y == d.last_split, d.name);
        }

        // A bounds fit (X2) around the triangle facing the sun: a one-layer array that holds it, and PerFrame carries
        // fit_shadow_bounds' matrix as cascade 0 over every view depth with an empty cascade 1. Back on cascades, the array
        // grows to two layers again and both hold the caster (the second framebuffer is re-attached).
        settings.shadow.fit = polymer::shadow_fit::bounds;
        settings.shadow.bounds = polymer::aabb_3d(float3(-0.5f, -0.5f, -0.1f), float3(0.5f, 0.5f, 0.1f));
        {
            probe->clear();
            renderer.render(basic, settings, out);
            const GLuint array = probe->size() == 3 ? static_cast<GLuint>((*probe)[1].frame_units[0]) : 0;
            gfx_gate_check(tally, renderer_gate_layers_hold_caster(array, 1), "renderer shadow bounds: one layer, holding the triangle facing the sun inside its clear");
            polymer::frame_uniforms::per_frame frame_block = {};
            const GLuint per_frame = probe->size() == 3 ? static_cast<GLuint>((*probe)[1].per_frame_buffer) : 0;
            if (per_frame != 0) glGetNamedBufferSubData(per_frame, 0, sizeof(frame_block), &frame_block);
            const polymer::shadow_cascades fit = polymer::fit_shadow_bounds(settings.shadow.bounds, basic.lights.directional[0].direction);
            const float largest = std::numeric_limits<float>::max();
            bool same_matrix = true;
            for (int c = 0; c < 4; ++c) same_matrix = same_matrix && maxelem(abs(frame_block.cascade_view_proj[0][c] - fit.shadow_matrices[0][c])) <= 1e-5f;
            gfx_gate_check(tally, per_frame != 0 && same_matrix && frame_block.cascade_split[0].x == -largest &&
                           frame_block.cascade_split[0].y == largest && frame_block.cascade_split[1].x > frame_block.cascade_split[1].y,
                           "renderer shadow bounds: PerFrame cascade 0 is fit_shadow_bounds' matrix over every view depth, cascade 1 holds no depth");
        }
        settings.shadow.fit = polymer::shadow_fit::cascades;
        {
            probe->clear();
            renderer.render(caster, settings, out);
            const GLuint array = probe->size() == 3 ? static_cast<GLuint>((*probe)[1].frame_units[0]) : 0;
            gfx_gate_check(tally, renderer_gate_layers_hold_caster(array, static_cast<GLint>(polymer::frame_uniforms::num_cascades)),
                           "renderer shadow: back on cascades after a bounds fit, every cascade layer holds the caster");
        }
        settings.shadow = saved_shadow;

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
                const polymer::frame_outputs o = renderer.render(scene_color, settings, out);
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

        // Light and shadow-box validation throw before any GL call
        polymer::frame_input too_many = basic;
        too_many.lights.directional.resize(5);
        bool threw = false;
        try { renderer.render(too_many, settings, out); }
        catch (const std::invalid_argument &) { threw = true; }
        gfx_gate_check(tally, threw, "renderer: 5 directional lights throw");

        polymer::frame_input bad_shadow = basic;
        bad_shadow.lights.shadow_light = 1;
        threw = false;
        try { renderer.render(bad_shadow, settings, out); }
        catch (const std::invalid_argument &) { threw = true; }
        gfx_gate_check(tally, threw, "renderer: shadow_light 1 with one directional light throws");

        polymer::renderer_settings empty_bounds = settings;
        empty_bounds.shadow.enabled = true;
        empty_bounds.shadow.fit = polymer::shadow_fit::bounds;
        threw = false;
        try { renderer.render(basic, empty_bounds, out); }
        catch (const std::invalid_argument &) { threw = true; }
        gfx_gate_check(tally, threw, "renderer: a bounds shadow fit with the default (empty) box throws");

        polymer::frame_input grazing = basic;
        grazing.lights.directional[0].direction = normalize(float3(1.f, 2.f, 0.f));
        polymer::renderer_settings no_extent = empty_bounds;
        no_extent.shadow.bounds = polymer::aabb_3d(float3(-1.f, -1.f, 0.f), float3(1.f, 1.f, 0.f));
        bool flat_threw = false;
        try { renderer.render(grazing, no_extent, out); }
        catch (const std::invalid_argument &) { flat_threw = true; }
        grazing.lights.directional[0].direction = float3(0.f, 0.f, 1.f);
        no_extent.shadow.bounds = polymer::aabb_3d(float3(0.f, 0.f, -1.f), float3(0.f, 0.f, 1.f));
        bool segment_threw = false;
        try { renderer.render(grazing, no_extent, out); }
        catch (const std::invalid_argument &) { segment_threw = true; }
        gfx_gate_check(tally, flat_threw && segment_threw, "renderer: a bounds shadow fit with no extent across the light throws (a flat box under a light in its plane, a segment along the light)");
    }
    catch (const std::exception & e)
    {
        gfx_gate_check(tally, false, std::string("renderer: ") + e.what());
    }

    renderer_gate_debug_draw(tally, asset_dir);
    renderer_gate_lib_functions(tally, asset_dir);
    renderer_gate_grid(tally, asset_dir);
}

// The indices of the items gather_frame made for an entity: its mesh, at world pose * local scale
inline std::vector<size_t> renderer_gate_items_of(const polymer::frame_input & frame, polymer::base_object & obj)
{
    const gl_mesh & mesh = obj.get_component<polymer::mesh_component>()->mesh.get();
    const polymer::transform_component * xform = obj.get_component<polymer::transform_component>();
    const float4x4 world = xform->get_world_transform().matrix() * polymer::make_scaling_matrix(xform->local_scale);
    std::vector<size_t> found;
    for (size_t i = 0; i < frame.items.size(); ++i) if (&frame.items[i].mesh.get() == &mesh && frame.items[i].world == world) found.push_back(i);
    return found;
}

// The material of the one item gather_frame made for an entity, or null
inline const polymer::base_material * renderer_gate_item_material(const polymer::frame_input & frame, polymer::base_object & obj)
{
    const std::vector<size_t> found = renderer_gate_items_of(frame, obj);
    return found.size() == 1 ? &frame.items[found[0]].material.get() : nullptr;
}

inline std::vector<size_t> renderer_gate_background_items(const polymer::frame_input & frame)
{
    std::vector<size_t> found;
    for (size_t i = 0; i < frame.items.size(); ++i) if (frame.items[i].material.get().queue == polymer::render_queue::background) found.push_back(i);
    return found;
}

// gather_frame (pc4-plan.md S6) on the pc4-materials fixture, the scene the shader gate imported last: items, flags,
// backgrounds, lights and overrides, the gathered frame through the core, then an override table, the sun and the point
// light changed in process (and restored), and the visible overload
inline void renderer_gate_gather(gfx_gate_tally & tally, polymer::scene & s, const std::string & asset_dir)
{
    try
    {
        polymer::base_object * sky_obj = s.get_object(polymer::entity("e0000001-0000-0000-0000-000000000001"));
        polymer::base_object * sun_obj = s.get_object(polymer::entity("e0000002-0000-0000-0000-000000000002"));
        polymer::base_object * ibl_obj = s.get_object(polymer::entity("e0000003-0000-0000-0000-000000000003"));
        polymer::base_object * point_obj = s.get_object(polymer::entity("e0000004-0000-0000-0000-000000000004"));
        polymer::base_object * floor_obj = s.get_object(polymer::entity("e0000005-0000-0000-0000-000000000005"));
        polymer::base_object * knot_obj = s.get_object(polymer::entity("e0000006-0000-0000-0000-000000000006"));
        polymer::base_object * bubble_obj = s.get_object(polymer::entity("e0000007-0000-0000-0000-000000000007"));
        polymer::base_object * dome_obj = s.get_object(polymer::entity("e0000009-0000-0000-0000-000000000009"));
        polymer::base_object * cube_obj = s.get_object(polymer::entity("e0000010-0000-0000-0000-000000000010"));
        if (!sky_obj || !sun_obj || !ibl_obj || !point_obj || !floor_obj || !knot_obj || !bubble_obj || !dome_obj || !cube_obj)
        {
            gfx_gate_check(tally, false, "renderer gather: the imported scene is not the pc4-materials fixture");
            return;
        }
        polymer::procedural_skybox_component & sky = *sky_obj->get_component<polymer::procedural_skybox_component>();
        polymer::directional_light_component & sun = *sun_obj->get_component<polymer::directional_light_component>();
        polymer::point_light_component & point = *point_obj->get_component<polymer::point_light_component>();
        polymer::material_component & knot_material = *knot_obj->get_component<polymer::material_component>();

        const polymer::render_view view = polymer::render_view_from_pose(polymer::lookat_rh(float3(0.f, 5.f, -5.f), float3(0.f, 3.5f, 0.f)), polymer::make_projection_matrix(1.3f, 16.f / 9.f, 0.01f, 24.f));
        const polymer::frame_input frame = polymer::gather_frame(s, view);

        size_t renderable = 0;
        bool one_each = true;
        bool flags = true;
        for (std::pair<const polymer::entity, polymer::base_object> & node : s.get_graph().graph_objects)
        {
            const polymer::material_component * material_c = node.second.get_component<polymer::material_component>();
            if (!material_c || !node.second.get_component<polymer::mesh_component>()) continue;
            ++renderable;
            const std::vector<size_t> found = renderer_gate_items_of(frame, node.second);
            if (found.size() != 1)
            {
                one_each = false;
                continue;
            }
            const polymer::draw_item & item = frame.items[found[0]];
            if (item.cast_shadow != material_c->cast_shadow || item.receive_shadow != material_c->receive_shadow) flags = false;
        }
        gfx_gate_check(tally, renderable >= 6 && one_each && frame.items.size() == renderable + 2,
                       "renderer gather: one item per entity with a material and a mesh (" + std::to_string(renderable) + "), plus 2 backgrounds (" + std::to_string(frame.items.size()) + " items)");
        gfx_gate_check(tally, flags, "renderer gather: every item's cast_shadow and receive_shadow are its component's");
        const std::vector<size_t> cube = renderer_gate_items_of(frame, *cube_obj);
        const std::vector<size_t> knot_items = renderer_gate_items_of(frame, *knot_obj);
        gfx_gate_check(tally, cube.size() == 1 && !frame.items[cube[0]].cast_shadow && knot_items.size() == 1 && frame.items[knot_items[0]].cast_shadow,
                       "renderer gather: the flagged cube does not cast, the torus knot with the same material does");

        const polymer::base_material * dome_material = renderer_gate_item_material(frame, *dome_obj);
        const polymer::base_material * floor_material = renderer_gate_item_material(frame, *floor_obj);
        const polymer::base_material * bubble_material = renderer_gate_item_material(frame, *bubble_obj);
        gfx_gate_check(tally, dome_material && floor_material && bubble_material &&
                       dome_material->queue == polymer::render_queue::opaque && renderer_gate_raster_equal(dome_material->raster, polymer::raster_from_material_properties(true, true, true, "")) &&
                       floor_material->queue == polymer::render_queue::opaque && renderer_gate_raster_equal(floor_material->raster, polymer::raster_from_material_properties(false, true, true, "")) &&
                       bubble_material->queue == polymer::render_queue::translucent && renderer_gate_raster_equal(bubble_material->raster, polymer::raster_from_material_properties(true, true, false, "alpha")),
                       "renderer gather: raster and queue follow the materials' properties (the dome cull none, the floor cull back, the bubble translucent, alpha, no depth write)");

        polymer::polymer_material & two_sided = *dome_obj->get_component<polymer::material_component>()->material.get();
        two_sided.double_sided.set(false);
        const polymer::base_material * flipped = renderer_gate_item_material(polymer::gather_frame(s, view), *dome_obj);
        const bool culls_back = flipped && flipped->raster.cull == polymer::cull_mode::back;
        two_sided.double_sided.set(true);
        polymer::sync_material_raster(two_sided);
        gfx_gate_check(tally, culls_back && two_sided.raster.cull == polymer::cull_mode::none, "renderer gather: double_sided set to false reaches the next gather (the dome culls back faces), and back");

        const std::vector<size_t> backgrounds = renderer_gate_background_items(frame);
        const float4x4 sky_world = polymer::make_translation_matrix(view.eye) * polymer::make_scaling_matrix(static_cast<float>(view.far_clip * 0.99));
        bool sky_item = false;
        bool ibl_item = false;
        for (const size_t i : backgrounds)
        {
            const polymer::draw_item & item = frame.items[i];
            if (&item.material.get() == &s.background.sky && &item.mesh.get() == &sky.sky.mesh() && item.sort_key == 0 && item.world == sky_world) sky_item = true;
            if (&item.material.get() == &s.background.ibl && &item.mesh.get() == &s.background.ibl_cube && item.sort_key == 1 && s.background.ibl_cube.has_data()) ibl_item = true;
        }
        gfx_gate_check(tally, backgrounds.size() == 2 && sky_item && ibl_item, "renderer gather: the backgrounds are the sky (key 0, the largest unclipped sphere at the eye) and the force_draw IBL cube (key 1)");
        gfx_gate_check(tally, s.background.sky.data.A == sky.sky.radiance_data().A && s.background.sky.data.Z == sky.sky.radiance_data().Z && s.background.sky.sun_direction == sky.sky.get_sun_direction(),
                       "renderer gather: the sky material holds the sky's radiance data and sun direction");

        const bool sun_ok = frame.lights.directional.size() == 1 && frame.lights.shadow_light == 0 && frame.lights.directional[0].direction == sky.sky.get_sun_direction() &&
                            frame.lights.directional[0].color == sun.data.color && frame.lights.directional[0].intensity == sun.data.intensity;
        gfx_gate_check(tally, sun_ok, "renderer gather: one directional light, the linked sun along the sky's direction with its colour and amount, shadow_light 0");
        const bool point_ok = frame.lights.points.size() == 1 && frame.lights.points[0].position == point.data.position && frame.lights.points[0].color == point.data.color && frame.lights.points[0].radius == point.data.radius;
        gfx_gate_check(tally, point_ok, "renderer gather: one point light, the component's");
        gfx_gate_check(tally, frame.ibl.irradiance != 0 && frame.ibl.radiance != 0 && frame.ibl.radiance_mips == 7, "renderer gather: the IBL probe names both cubemaps, radiance with its 7 mips");

        bool no_overrides = true;
        for (const polymer::draw_item & item : frame.items) if (item.overrides) no_overrides = false;
        gfx_gate_check(tally, no_overrides, "renderer gather: no item has overrides while every override table is empty");

        renderer_gate_no_gl_error();
        polymer::pbr_renderer renderer(asset_dir);
        polymer::renderer_settings settings;
        settings.shadow.enabled = true;
        const polymer::frame_outputs o = renderer.render(frame, settings, polymer::output_target{0, int4(0, 0, 64, 48)});
        gfx_gate_check(tally, renderer_gate_no_gl_error() && o.display != 0 && o.render_size == int2(64, 48), "renderer gather: the gathered frame renders through the core with no GL error");

        const polymer::uniform_override_t saved = knot_material.override_table;
        knot_material.override_table.table["u_roughness"] = polymer::property<float>(0.25f);
        const polymer::frame_input with_override = polymer::gather_frame(s, view);
        size_t overridden = 0;
        for (const polymer::draw_item & item : with_override.items) if (item.overrides) ++overridden;
        const std::vector<size_t> knot = renderer_gate_items_of(with_override, *knot_obj);
        const bool on_knot = knot.size() == 1 && with_override.items[knot[0]].overrides && &with_override.items[knot[0]].overrides->get() == &knot_material.override_table;
        knot_material.override_table = saved;
        gfx_gate_check(tally, overridden == 1 && on_knot, "renderer gather: a non-empty override table reaches its own item only");

        sun.enabled = false;
        const polymer::frame_input no_sun = polymer::gather_frame(s, view);
        sun.enabled = true;
        gfx_gate_check(tally, no_sun.lights.directional.empty() && no_sun.lights.shadow_light == -1 && renderer_gate_background_items(no_sun).size() == 2,
                       "renderer gather: with the sun disabled, no directional light, shadow_light -1, the sky still drawn");

        point.enabled = false;
        const polymer::frame_input no_point = polymer::gather_frame(s, view);
        point.enabled = true;
        gfx_gate_check(tally, no_point.lights.points.empty() && no_point.lights.directional.size() == 1, "renderer gather: with the point light disabled, no point light");

        // An unlinked directional light, added to the cube for two gathers and removed
        polymer::directional_light_component unlinked;
        unlinked.data.direction = normalize(float3(-1.f, 1.f, 0.f));
        unlinked.data.color = float3(0.5f, 0.25f, 1.f);
        unlinked.data.intensity = 3.f;
        cube_obj->add_component(unlinked);
        const polymer::frame_input two_lights = polymer::gather_frame(s, view);
        sun.enabled = false;
        const polymer::frame_input unlinked_only = polymer::gather_frame(s, view);
        sun.enabled = true;
        cube_obj->remove_component<polymer::directional_light_component>();
        const bool unlinked_second = two_lights.lights.directional.size() == 2 && two_lights.lights.shadow_light == 0 && two_lights.lights.directional[0].direction == sky.sky.get_sun_direction() &&
                                     two_lights.lights.directional[1].direction == unlinked.data.direction && two_lights.lights.directional[1].color == unlinked.data.color &&
                                     two_lights.lights.directional[1].intensity == unlinked.data.intensity;
        gfx_gate_check(tally, unlinked_second, "renderer gather: an unlinked directional light follows the linked sun along its own direction, shadow_light 0");
        gfx_gate_check(tally, unlinked_only.lights.directional.size() == 1 && unlinked_only.lights.shadow_light == -1 && unlinked_only.lights.directional[0].direction == unlinked.data.direction,
                       "renderer gather: with the sun disabled, the unlinked light alone and shadow_light -1");
        gfx_gate_check(tally, polymer::gather_frame(s, view).lights.directional.size() == 1, "renderer gather: the unlinked light is gone once its component is removed");

        const polymer::frame_input visible = polymer::gather_frame(s, view, {cube_obj->get_entity(), ibl_obj->get_entity()});
        gfx_gate_check(tally, visible.items.size() == 3 && renderer_gate_items_of(visible, *cube_obj).size() == 1 && renderer_gate_background_items(visible).size() == 2 &&
                       visible.lights.directional.size() == 1 && visible.lights.points.size() == 1,
                       "renderer gather: the visible overload takes items from the list only (the cube; the IBL entity has none), lights and backgrounds from the scene");
    }
    catch (const std::exception & e)
    {
        gfx_gate_check(tally, false, std::string("renderer gather: ") + e.what());
    }
}

#endif // end polymer_editor_renderer_gate_hpp
