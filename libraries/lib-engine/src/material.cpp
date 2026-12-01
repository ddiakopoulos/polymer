#include "polymer-engine/renderer/renderer-pbr.hpp"
#include "polymer-engine/material.hpp"
#include "polymer-engine/shader.hpp"
#include "polymer-engine/shader-library.hpp"
#include "polymer-engine/scene.hpp"
#include "polymer-engine/renderer/render-frame.hpp"

using namespace polymer;

// The renderer core's frame units, set by name until the shaders declare their bindings. Inactive names are ignored.
inline void bind_frame_sampler_names(gl_shader & program)
{
    program.uniform("s_csmArray", 16);
    program.uniform("sc_irradiance", 18);
    program.uniform("sc_radiance", 19);
    program.uniform("s_dfg_lut", 20);
    program.uniform("s_sceneColor", 21);
    program.uniform("s_sceneDepth", 22);
}

// The sky and IBL backdrop draw behind everything, as the old renderer's skybox pass did
inline void set_background_raster(next::base_material & material)
{
    material.queue = next::render_queue::background;
    material.raster.cull = cull_mode::none;
    material.raster.depth_test = false;
    material.raster.depth_write = false;
    material.cast_shadows = false;
}

//////////////////////////
//   Default Material   //
//////////////////////////

polymer_default_material::polymer_default_material()
{
    shader = shader_handle("default-shader");
}

gl_shader & polymer_default_material::bind(const next::draw_item & item, const next::draw_context & ctx)
{
    resolve_variants();
    return compiled_shader->shader;
}

void polymer_default_material::use()
{
    resolve_variants();
    compiled_shader->shader.bind();
}

void polymer_default_material::resolve_variants()
{
    if (!compiled_shader)
    {
        std::shared_ptr<gl_shader_asset> asset = shader.get();
        compiled_shader = asset->get_variant();
    }
}

uint32_t polymer_default_material::id()
{
    resolve_variants();
    return compiled_shader->shader.handle();
}

/////////////////////////////
//   Procedural Material   //
/////////////////////////////

polymer_procedural_material::polymer_procedural_material() {}

// resolve_variants() runs before update_uniform_func: callbacks dereference compiled_shader (engine-procedural-material).
gl_shader & polymer_procedural_material::bind(const next::draw_item & item, const next::draw_context & ctx)
{
    if (!shader.assigned()) throw std::runtime_error("polymer_procedural_material::bind: no shader assigned (shader handle '" + shader.name + "')");
    resolve_variants();
    if (update_uniform_func) update_uniform_func();
    gl_shader & program = compiled_shader->shader;
    program.uniform("u_opacity", opacity);
    return program;
}

void polymer_procedural_material::use()
{
    if (!shader.assigned()) return;
    resolve_variants();
    compiled_shader->shader.bind();
    compiled_shader->shader.uniform("u_opacity", opacity);
}

void polymer_procedural_material::resolve_variants()
{
    if (!compiled_shader && shader.assigned())
    {
        std::shared_ptr<gl_shader_asset> asset = shader.get();
        compiled_shader = asset->get_variant();
    }
}

uint32_t polymer_procedural_material::id()
{
    if (!shader.assigned()) return 0;
    resolve_variants();
    return compiled_shader->shader.handle();
}

void polymer_procedural_material::update_uniforms(material_component * comp)
{
    if (update_uniform_func)
    {
        resolve_variants();
        update_uniform_func();
    }
}

////////////////////////////
//   Wireframe Material   //
////////////////////////////

polymer_wireframe_material::polymer_wireframe_material()
{
    shader = shader_handle("renderer-wireframe");
    cast_shadows = false;
    raster.blend = polymer::blend_mode::alpha;
}

gl_shader & polymer_wireframe_material::bind(const next::draw_item & item, const next::draw_context & ctx)
{
    resolve_variants();
    gl_shader & program = compiled_shader->shader;
    program.uniform("u_color", float4(color.xyz(), opacity));
    return program;
}

void polymer_wireframe_material::use()
{
    resolve_variants();
    compiled_shader->shader.bind();
    compiled_shader->shader.uniform("u_color", float4(color.xyz(), opacity));
}

void polymer_wireframe_material::resolve_variants()
{
    if (!compiled_shader)
    {
        std::shared_ptr<gl_shader_asset> asset = shader.get();
        compiled_shader = asset->get_variant();
    }
}

uint32_t polymer_wireframe_material::id()
{
    resolve_variants();
    return compiled_shader->shader.handle();
}

/////////////////////////////////////////
//   Lambertian Blinn-Phong Material   //
/////////////////////////////////////////

polymer_blinn_phong_standard::polymer_blinn_phong_standard()
{
    shader = shader_handle("phong-forward-lighting");
}

// No uniform overrides: the old update_uniforms never applied them either.
gl_shader & polymer_blinn_phong_standard::bind(const next::draw_item & item, const next::draw_context & ctx)
{
    resolve_variants();
    gl_shader & program = compiled_shader->shader;

    program.uniform("u_diffuseColor", diffuseColor);
    program.uniform("u_specularColor", specularColor);
    program.uniform("u_specularShininess", specularShininess);
    program.uniform("u_specularStrength", specularStrength);
    program.uniform("u_opacity", opacity);
    program.uniform("u_texCoordScale", float2(texcoordScale));

    int unit = 0;
    if (compiled_shader->enabled("HAS_DIFFUSE_MAP")) program.texture("s_diffuse", unit++, diffuse.get(), GL_TEXTURE_2D);
    if (compiled_shader->enabled("HAS_NORMAL_MAP")) program.texture("s_normal", unit++, normal.get(), GL_TEXTURE_2D);

    bind_frame_sampler_names(program);
    return program;
}

void polymer_blinn_phong_standard::resolve_variants()
{
    std::vector<std::string> processed_defines;

    // Required Features
    processed_defines.push_back("ENABLE_SHADOWS");
    processed_defines.push_back("TWO_CASCADES");
    processed_defines.push_back("USE_PCF_3X3");

    // Material slots
    if (diffuse.assigned()) processed_defines.push_back("HAS_DIFFUSE_MAP");
    if (normal.assigned()) processed_defines.push_back("HAS_NORMAL_MAP");

    const auto variant_hash = shader.get()->hash(processed_defines);

    // First time
    if (!compiled_shader)
    {
        compiled_shader = shader.get()->get_variant(processed_defines);
    }
    else if (compiled_shader->hash != variant_hash)
    {
        // We updated the set of defines and need to recompile
        compiled_shader = shader.get()->get_variant(processed_defines);
    }
}

uint32_t polymer_blinn_phong_standard::id()
{
    resolve_variants();
    return compiled_shader->shader.handle();
}

void polymer_blinn_phong_standard::use()
{
    resolve_variants();
    gl_shader & program = compiled_shader->shader;
    program.bind();
}

void polymer_blinn_phong_standard::update_uniforms(material_component * comp)
{
    resolve_variants();
    gl_shader & program = compiled_shader->shader;
    program.bind();

    program.uniform("u_diffuseColor", diffuseColor);
    program.uniform("u_specularColor", specularColor);
    program.uniform("u_specularShininess", specularShininess);
    program.uniform("u_specularStrength", specularStrength);
    program.uniform("u_opacity", opacity);

    program.uniform("u_texCoordScale", float2(texcoordScale));
    bindpoint = 0;

    if (compiled_shader->enabled("HAS_DIFFUSE_MAP")) program.texture("s_diffuse", bindpoint++, diffuse.get(), GL_TEXTURE_2D);
    if (compiled_shader->enabled("HAS_NORMAL_MAP")) program.texture("s_normal", bindpoint++, normal.get(), GL_TEXTURE_2D);

    program.unbind();
}

void polymer_blinn_phong_standard::update_uniforms_shadow(GLuint handle)
{
    resolve_variants();
    gl_shader & program = compiled_shader->shader;
    if (!compiled_shader->enabled("ENABLE_SHADOWS")) throw std::runtime_error("should not be called unless ENABLE_SHADOWS is defined.");

    program.bind();
    program.texture("s_csmArray", bindpoint++, handle, GL_TEXTURE_2D_ARRAY);
    program.unbind();
}

//////////////////////////////////////////////////////
//   Physically-Based Metallic-Roughness Material   //
//////////////////////////////////////////////////////

polymer_pbr_standard::polymer_pbr_standard()
{
    shader = shader_handle("pbr-forward-lighting");
}

gl_shader & polymer_pbr_standard::bind(const next::draw_item & item, const next::draw_context & ctx)
{
    resolve_variants();
    gl_shader & program = compiled_shader->shader;

    program.uniform("u_opacity", opacity);

    apply_uniform_table(program, uniform_table);
    if (item.overrides) apply_uniform_table(program, item.overrides->get().table);

    int unit = 0;
    if (compiled_shader->enabled("HAS_ALBEDO_MAP"))    program.texture("s_albedo",    unit++, albedo.get(),    GL_TEXTURE_2D);
    if (compiled_shader->enabled("HAS_NORMAL_MAP"))    program.texture("s_normal",    unit++, normal.get(),    GL_TEXTURE_2D);
    if (compiled_shader->enabled("HAS_ROUGHNESS_MAP")) program.texture("s_roughness", unit++, roughness.get(), GL_TEXTURE_2D);
    if (compiled_shader->enabled("HAS_METALNESS_MAP")) program.texture("s_metallic",  unit++, metallic.get(),  GL_TEXTURE_2D);
    if (compiled_shader->enabled("HAS_EMISSIVE_MAP"))  program.texture("s_emissive",  unit++, emissive.get(),  GL_TEXTURE_2D);
    if (compiled_shader->enabled("HAS_HEIGHT_MAP"))    program.texture("s_height",    unit++, height.get(),    GL_TEXTURE_2D);
    if (compiled_shader->enabled("HAS_OCCLUSION_MAP")) program.texture("s_occlusion", unit++, occlusion.get(), GL_TEXTURE_2D);

    bind_frame_sampler_names(program);
    return program;
}

void polymer_pbr_standard::resolve_variants()
{
    std::vector<std::string> processed_defines;

    // Required Features
    processed_defines.push_back("ENABLE_SHADOWS");
    processed_defines.push_back("TWO_CASCADES");
    processed_defines.push_back("USE_PCF_3X3");
    processed_defines.push_back("USE_IMAGE_BASED_LIGHTING");

    // Material slots
    if (albedo.assigned())    processed_defines.push_back("HAS_ALBEDO_MAP");
    if (roughness.assigned()) processed_defines.push_back("HAS_ROUGHNESS_MAP");
    if (metallic.assigned())  processed_defines.push_back("HAS_METALNESS_MAP");
    if (normal.assigned())    processed_defines.push_back("HAS_NORMAL_MAP");
    if (occlusion.assigned()) processed_defines.push_back("HAS_OCCLUSION_MAP");
    if (emissive.assigned())  processed_defines.push_back("HAS_EMISSIVE_MAP");

    const auto variant_hash = shader.get()->hash(processed_defines);

    if (!compiled_shader)
    {
        compiled_shader = shader.get()->get_variant(processed_defines);
    }
    else if (compiled_shader->hash != variant_hash)
    {
        compiled_shader = shader.get()->get_variant(processed_defines);
    }
}

uint32_t polymer_pbr_standard::id()
{
    resolve_variants();
    return compiled_shader->shader.handle();
}

void polymer_pbr_standard::update_uniforms(material_component * comp)
{
    resolve_variants();
    gl_shader & program = compiled_shader->shader;
    program.bind();

    program.uniform("u_opacity", opacity);

    apply_uniform_table(program, uniform_table);
    apply_uniform_table(program, comp->override_table.table);

    bindpoint = 0;

    if (compiled_shader->enabled("HAS_ALBEDO_MAP"))    program.texture("s_albedo",    bindpoint++, albedo.get(),    GL_TEXTURE_2D);
    if (compiled_shader->enabled("HAS_NORMAL_MAP"))    program.texture("s_normal",    bindpoint++, normal.get(),    GL_TEXTURE_2D);
    if (compiled_shader->enabled("HAS_ROUGHNESS_MAP")) program.texture("s_roughness", bindpoint++, roughness.get(), GL_TEXTURE_2D);
    if (compiled_shader->enabled("HAS_METALNESS_MAP")) program.texture("s_metallic",  bindpoint++, metallic.get(),  GL_TEXTURE_2D);
    if (compiled_shader->enabled("HAS_EMISSIVE_MAP"))  program.texture("s_emissive",  bindpoint++, emissive.get(),  GL_TEXTURE_2D);
    if (compiled_shader->enabled("HAS_HEIGHT_MAP"))    program.texture("s_height",    bindpoint++, height.get(),    GL_TEXTURE_2D);
    if (compiled_shader->enabled("HAS_OCCLUSION_MAP")) program.texture("s_occlusion", bindpoint++, occlusion.get(), GL_TEXTURE_2D);

    program.unbind();
}

void polymer_pbr_standard::update_uniforms_ibl(GLuint irradiance, GLuint radiance, GLuint dfg_lut)
{
    resolve_variants();
    gl_shader & program = compiled_shader->shader;
    if (!compiled_shader->enabled("USE_IMAGE_BASED_LIGHTING")) throw std::runtime_error("should not be called unless USE_IMAGE_BASED_LIGHTING is defined.");

    program.bind();
    program.texture("sc_irradiance", bindpoint++, irradiance, GL_TEXTURE_CUBE_MAP);
    program.texture("sc_radiance", bindpoint++, radiance, GL_TEXTURE_CUBE_MAP);
    program.texture("s_dfg_lut", bindpoint++, dfg_lut, GL_TEXTURE_2D);
    program.unbind();
}

void polymer_pbr_standard::update_uniforms_shadow(GLuint handle)
{
    resolve_variants();
    gl_shader & program = compiled_shader->shader;
    if (!compiled_shader->enabled("ENABLE_SHADOWS")) throw std::runtime_error("should not be called unless ENABLE_SHADOWS is defined.");

    program.bind();
    program.texture("s_csmArray", bindpoint++, handle, GL_TEXTURE_2D_ARRAY);
    program.unbind();
}

void polymer_pbr_standard::use()
{
    resolve_variants();
    compiled_shader->shader.bind();
}

////////////////////////////////////////
//   PBR Bubble (Thin-Wall) Material  //
////////////////////////////////////////

polymer_pbr_bubble::polymer_pbr_bubble()
{
    shader = shader_handle("bubble-forward-lighting");
    depth_write = false;
    cast_shadows = false;
    raster.blend = polymer::blend_mode::alpha;
    raster.depth_write = false;
    queue = next::render_queue::translucent;
    reads_scene_color = true;
}

gl_shader & polymer_pbr_bubble::bind(const next::draw_item & item, const next::draw_context & ctx)
{
    resolve_variants();
    gl_shader & program = compiled_shader->shader;

    program.uniform("u_opacity", opacity);

    apply_uniform_table(program, uniform_table);
    if (item.overrides) apply_uniform_table(program, item.overrides->get().table);

    int unit = 0;
    if (compiled_shader->enabled("HAS_NORMAL_MAP"))    program.texture("s_normal",    unit++, normal.get(),    GL_TEXTURE_2D);
    if (compiled_shader->enabled("HAS_THICKNESS_MAP")) program.texture("s_thickness", unit++, thickness.get(), GL_TEXTURE_2D);

    bind_frame_sampler_names(program);
    program.uniform("u_screenResolution", float2(ctx.render_size));
    return program;
}

void polymer_pbr_bubble::resolve_variants()
{
    std::vector<std::string> processed_defines;

    processed_defines.push_back("USE_IMAGE_BASED_LIGHTING");
    processed_defines.push_back("USE_SCREEN_SPACE_REFRACTION");

    if (normal.assigned()) processed_defines.push_back("HAS_NORMAL_MAP");
    if (thickness.assigned()) processed_defines.push_back("HAS_THICKNESS_MAP");

    const auto variant_hash = shader.get()->hash(processed_defines);

    if (!compiled_shader)
    {
        compiled_shader = shader.get()->get_variant(processed_defines);
    }
    else if (compiled_shader->hash != variant_hash)
    {
        compiled_shader = shader.get()->get_variant(processed_defines);
    }
}

uint32_t polymer_pbr_bubble::id()
{
    resolve_variants();
    return compiled_shader->shader.handle();
}

void polymer_pbr_bubble::update_uniforms(material_component * comp)
{
    resolve_variants();
    gl_shader & program = compiled_shader->shader;
    program.bind();

    program.uniform("u_opacity", opacity);

    apply_uniform_table(program, uniform_table);
    apply_uniform_table(program, comp->override_table.table);

    bindpoint = 0;

    if (compiled_shader->enabled("HAS_NORMAL_MAP"))    program.texture("s_normal",    bindpoint++, normal.get(),    GL_TEXTURE_2D);
    if (compiled_shader->enabled("HAS_THICKNESS_MAP")) program.texture("s_thickness", bindpoint++, thickness.get(), GL_TEXTURE_2D);

    program.unbind();
}

void polymer_pbr_bubble::update_uniforms_ibl(GLuint irradiance, GLuint radiance, GLuint dfg_lut)
{
    resolve_variants();
    gl_shader & program = compiled_shader->shader;
    if (!compiled_shader->enabled("USE_IMAGE_BASED_LIGHTING")) throw std::runtime_error("should not be called unless USE_IMAGE_BASED_LIGHTING is defined.");

    program.bind();
    program.texture("sc_irradiance", bindpoint++, irradiance, GL_TEXTURE_CUBE_MAP);
    program.texture("sc_radiance", bindpoint++, radiance, GL_TEXTURE_CUBE_MAP);
    program.texture("s_dfg_lut", bindpoint++, dfg_lut, GL_TEXTURE_2D);
    program.unbind();
}

void polymer_pbr_bubble::update_uniforms_refraction(GLuint scene_color, GLuint scene_depth, float2 resolution)
{
    resolve_variants();
    gl_shader & program = compiled_shader->shader;
    if (!compiled_shader->enabled("USE_SCREEN_SPACE_REFRACTION")) throw std::runtime_error("should not be called unless USE_SCREEN_SPACE_REFRACTION is defined.");

    program.bind();
    program.texture("s_sceneColor", bindpoint++, scene_color, GL_TEXTURE_2D);
    program.texture("s_sceneDepth", bindpoint++, scene_depth, GL_TEXTURE_2D);
    program.uniform("u_screenResolution", resolution);
    program.unbind();
}

void polymer_pbr_bubble::use()
{
    resolve_variants();
    compiled_shader->shader.bind();
}

//////////////////////////////
//   Background Materials   //
//////////////////////////////

hosek_sky_material::hosek_sky_material()
{
    set_background_raster(*this);
}

gl_shader & hosek_sky_material::bind(const next::draw_item & item, const next::draw_context & ctx)
{
    gl_shader & shader = program.get()->get();
    shader.uniform("ViewProjection", ctx.view.projection * ctx.view.view);
    shader.uniform("World", item.world);
    shader.uniform("A", data.A);
    shader.uniform("B", data.B);
    shader.uniform("C", data.C);
    shader.uniform("D", data.D);
    shader.uniform("E", data.E);
    shader.uniform("F", data.F);
    shader.uniform("G", data.G);
    shader.uniform("H", data.H);
    shader.uniform("I", data.I);
    shader.uniform("Z", data.Z);
    shader.uniform("SunDirection", sun_direction);
    return shader;
}

ibl_background_material::ibl_background_material()
{
    set_background_raster(*this);
}

gl_shader & ibl_background_material::bind(const next::draw_item & item, const next::draw_context & ctx)
{
    float4x4 rotation = ctx.view.view;
    rotation[3] = float4(0, 0, 0, 1);

    gl_shader & shader = program.get()->get();
    shader.uniform("u_mvp", ctx.view.projection * rotation);
    shader.uniform("sc_ibl", 19);
    return shader;
}
