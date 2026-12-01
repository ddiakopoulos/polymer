#pragma once

#ifndef polymer_material_asset_hpp
#define polymer_material_asset_hpp

#include "polymer-gfx-gl/gl-api.hpp"

#include "polymer-core/math/math-core.hpp"
#include "polymer-core/tools/property.hpp"

#include "polymer-engine/asset/asset-handle-utils.hpp"
#include "polymer-engine/shader-library.hpp"
#include "polymer-engine/serialization.hpp"
#include "polymer-engine/ecs/typeid.hpp"
#include "polymer-engine/renderer/uniform-override.hpp"
#include "polymer-engine/renderer/base-material.hpp"
#include "polymer-engine/renderer/renderer-procedural-sky.hpp"

#include "nlohmann/json.hpp"

#include "nonstd/optional.hpp"
#include "nonstd/variant.hpp"

namespace polymer
{
    struct material_component;

    using json = nlohmann::json;

    typedef std::shared_ptr<polymer::shader_variant> cached_variant;

    ///////////////////////
    //   base_material   //
    ///////////////////////
    
    struct base_material : public next::base_material
    {
        polymer::property<float> opacity{ 1.f };
        polymer::property<bool> double_sided{ true };
        polymer::property<bool> depth_write{ true };
        polymer::property<bool> depth_read{ true };
        polymer::property<std::string> blend_mode;
        mutable cached_variant compiled_shader{ nullptr };  // cached on first access (because needs to happen on GL thread)
        shader_handle shader;                               // typically set during object inflation / deserialization
        virtual void update_uniforms(material_component * comp = nullptr) {} // generic interface for overriding specific uniform sets
        virtual void use() {}                               // generic interface for binding the program
        virtual void resolve_variants() = 0;                // all overridden functions need to call this to cache the shader
        virtual uint32_t id() = 0;                          // returns the gl handle, used for sorting materials by type to minimize state changes in the renderer
    };

    //////////////////////////////////
    //   polymer_default_material   //
    //////////////////////////////////

    struct polymer_default_material final : public base_material
    {
        polymer_default_material();
        virtual gl_shader & bind(const next::draw_item & item, const next::draw_context & ctx) override final;
        virtual void use() override final;
        virtual void resolve_variants() override final;
        virtual uint32_t id() override final;
    };
    POLYMER_SETUP_TYPEID(polymer_default_material);

    template<class F> void visit_fields(polymer_default_material & o, F f) {}
    inline void to_json(json & j, const polymer_default_material & p) {}
    inline void from_json(const json & archive, polymer_default_material & m) {}

    /////////////////////////////////////
    //   polymer_procedural_material   //
    /////////////////////////////////////

    struct polymer_procedural_material final : public base_material
    {
        polymer_procedural_material();
        virtual gl_shader & bind(const next::draw_item & item, const next::draw_context & ctx) override final;
        virtual void use() override final;
        virtual void resolve_variants() override final;
        virtual uint32_t id() override final;
        virtual void update_uniforms(material_component * comp = nullptr) override final;
        std::function<void()> update_uniform_func;
    };
    POLYMER_SETUP_TYPEID(polymer_procedural_material);

    template<class F> void visit_fields(polymer_procedural_material & o, F f) {}
    inline void to_json(json & j, const polymer_procedural_material & p) {}
    inline void from_json(const json & archive, polymer_procedural_material & m) {}

    ////////////////////////////////////
    //   polymer_wireframe_material   //
    ////////////////////////////////////

    struct polymer_wireframe_material final : public base_material
    {
        float4 color{ 1, 1, 1, 1}; // opacity is actually taken from base_material
        polymer_wireframe_material();
        virtual gl_shader & bind(const next::draw_item & item, const next::draw_context & ctx) override final;
        virtual void use() override final;
        virtual void resolve_variants() override final;
        virtual uint32_t id() override final;
    };
    POLYMER_SETUP_TYPEID(polymer_wireframe_material);

    template<class F> void visit_fields(polymer_wireframe_material & o, F f) {}
    inline void to_json(json & j, const polymer_wireframe_material & p) {}
    inline void from_json(const json & archive, polymer_wireframe_material & m) {}

    //////////////////////////////////////
    //   polymer_blinn_phong_standard   //
    //////////////////////////////////////

    class polymer_blinn_phong_standard final : public base_material
    {
        int bindpoint = 0;

    public:

        polymer_blinn_phong_standard();
        virtual gl_shader & bind(const next::draw_item & item, const next::draw_context & ctx) override final;
        virtual void use() override final;
        virtual void resolve_variants() override final;
        virtual uint32_t id() override final;
        virtual void update_uniforms(material_component * comp = nullptr) override final;

        void update_uniforms_shadow(GLuint handle);

        float2 texcoordScale{ 1.f, 1.f };

        texture_handle diffuse;
        texture_handle normal;

        float3 diffuseColor {1.f, 1.f, 1.f};
        float3 specularColor {1.f, 1.f, 1.f};
        float specularShininess {1.f};
        float specularStrength {2.f};
    };
    POLYMER_SETUP_TYPEID(polymer_blinn_phong_standard);

    template<class F> void visit_fields(polymer_blinn_phong_standard & o, F f)
    {
        f("opacity", o.opacity.raw(), range_metadata<float>{ 0.f, 1.f });
        f("double_sided", o.double_sided.raw());
        f("depth_write", o.depth_write.raw());
        f("depth_read", o.depth_read.raw());
        f("cast_shadows", o.cast_shadows);
        f("blend_factor", o.blend_mode.raw());

        f("diffuse_color", o.diffuseColor);
        f("specular_color", o.specularColor);
        f("specular_shininess", o.specularShininess);
        f("specular_strength", o.specularStrength);
        f("texcoord_scale", o.texcoordScale, range_metadata<float>{ -16.f, 16.f });
        f("diffuse_handle", o.diffuse);
        f("normal_handle", o.normal);
        f("program_handle", o.shader, editor_hidden{}); // hidden because shaders are tied to materials

        o.resolve_variants(); // trigger recompile if a property has been changed
    }

    inline void to_json(json & j, const polymer_blinn_phong_standard & p) {

        visit_fields(const_cast<polymer_blinn_phong_standard&>(p), [&j](const char * name, auto & field, auto... metadata) {
            j[name] = field;
        });
    }

    inline void from_json(const json & archive, polymer_blinn_phong_standard & m) {
        visit_fields(m, [&archive](const char * name, auto & field, auto... metadata) {
            try { field = archive.at(name).get<std::remove_reference_t<decltype(field)>>(); }
            catch (const std::exception & e) { log::get()->import_log->info("{} not found in json", e.what()); }
        });
    }

    //////////////////////////////
    //   polymer_pbr_standard   //
    //////////////////////////////

    class polymer_pbr_standard final : public base_material
    {
        int bindpoint = 0;

    public:

        polymer_pbr_standard();

        virtual gl_shader & bind(const next::draw_item & item, const next::draw_context & ctx) override final;
        virtual void update_uniforms(material_component * comp = nullptr) override final;
        virtual void use() override final;
        virtual void resolve_variants() override final;
        virtual uint32_t id() override final;

        void update_uniforms_shadow(GLuint handle);
        void update_uniforms_ibl(GLuint irradiance, GLuint radiance, GLuint dfg_lut);

        std::unordered_map<std::string, uniform_variant_t> uniform_table
        {
            {"u_albedo",            polymer::property<float3>({1.f, 1.f, 1.f}) },
            {"u_roughness",         polymer::property<float>(0.04f) },
            {"u_metallic",          polymer::property<float>(1.f) },
            {"u_emissive",          polymer::property<float3>({0.f, 0.f, 0.f}) },
            {"u_emissiveStrength",  polymer::property<float>(0.f) },
            {"u_specularLevel",     polymer::property<float>(0.01f) },
            {"u_reflectance",       polymer::property<float>(0.5f) },
            {"u_occlusionStrength", polymer::property<float>(1.f) },
            {"u_ambientStrength",   polymer::property<float>(1.f) },
            {"u_shadowOpacity",     polymer::property<float>(1.f) },
            {"u_texCoordScale",     polymer::property<float2>({1.f, 1.f}) },
            {"u_clearCoat",         polymer::property<float>(0.f) },
            {"u_clearCoatRoughness", polymer::property<float>(0.f) }
        };

        texture_handle albedo;
        texture_handle normal;
        texture_handle metallic;
        texture_handle roughness;
        texture_handle emissive;
        texture_handle height;
        texture_handle occlusion;
    };

    POLYMER_SETUP_TYPEID(polymer_pbr_standard);

    template<class F> void visit_fields(polymer_pbr_standard & o, F f)
    {
        f("opacity", o.opacity.raw(), range_metadata<float>{ 0.f, 1.f });
        f("double_sided", o.double_sided.raw());
        f("depth_write", o.depth_write.raw());
        f("depth_read", o.depth_read.raw());
        f("cast_shadows", o.cast_shadows);
        f("blend_factor", o.blend_mode.raw());

        for (auto & uniform : o.uniform_table)
        {
            if (auto * val = nonstd::get_if<polymer::property<int>>(&uniform.second))    f(uniform.first.c_str(), (*val).raw());
            if (auto * val = nonstd::get_if<polymer::property<float>>(&uniform.second))  f(uniform.first.c_str(), (*val).raw());
            if (auto * val = nonstd::get_if<polymer::property<float2>>(&uniform.second)) f(uniform.first.c_str(), (*val).raw());
            if (auto * val = nonstd::get_if<polymer::property<float3>>(&uniform.second)) f(uniform.first.c_str(), (*val).raw());
            if (auto * val = nonstd::get_if<polymer::property<float4>>(&uniform.second)) f(uniform.first.c_str(), (*val).raw());
        }

        f("albedo_handle", o.albedo);
        f("normal_handle", o.normal);
        f("metallic_handle", o.metallic);
        f("roughness_handle", o.roughness);
        f("emissive_handle", o.emissive);
        f("height_handle", o.height);
        f("occlusion_handle", o.occlusion);
        f("program_handle", o.shader, editor_hidden{}); // hidden because shaders are tied to materials

        o.resolve_variants(); // trigger recompile if a property has been changed
    }

    inline void to_json(json & j, const polymer_pbr_standard & p) {
        visit_fields(const_cast<polymer_pbr_standard&>(p), [&j](const char * name, auto & field, auto... metadata) { 
            j[name] = field;
        });
    }

    inline void from_json(const json & archive, polymer_pbr_standard & m) {
        visit_fields(m, [&archive](const char * name, auto & field, auto... metadata) {
            try { field = archive.at(name).get<std::remove_reference_t<decltype(field)>>(); }
            catch (const std::exception & e) { log::get()->import_log->info("{} not found in json", e.what()); }
        });
    }

    ////////////////////////////
    //   polymer_pbr_bubble   //
    ////////////////////////////

    class polymer_pbr_bubble final : public base_material
    {
        int bindpoint = 0;

    public:

        polymer_pbr_bubble();

        virtual gl_shader & bind(const next::draw_item & item, const next::draw_context & ctx) override final;
        virtual void update_uniforms(material_component * comp = nullptr) override final;
        virtual void use() override final;
        virtual void resolve_variants() override final;
        virtual uint32_t id() override final;

        void update_uniforms_ibl(GLuint irradiance, GLuint radiance, GLuint dfg_lut);
        void update_uniforms_refraction(GLuint scene_color, GLuint scene_depth, float2 resolution);

        std::unordered_map<std::string, uniform_variant_t> uniform_table
        {
            {"u_ior",                polymer::property<float>(1.15f) },
            {"u_roughness",          polymer::property<float>(0.50f) },
            {"u_transmission",       polymer::property<float>(0.25f) },
            {"u_refractionScale",    polymer::property<float>(0.00f) },
            {"u_tintColor",          polymer::property<float3>({0.95f, 0.98f, 1.0f}) },
            {"u_absorptionDistance", polymer::property<float>(0.25f) },
            {"u_normalStrength",     polymer::property<float>(1.0f) },
            {"u_filmThicknessNm",    polymer::property<float>(400.0f) },
            {"u_filmIor",            polymer::property<float>(1.30f) },
            {"u_iridescenceStrength", polymer::property<float>(1.0f) },
            {"u_iridescenceNoiseScale", polymer::property<float>(4.0f) },
            {"u_iridescenceNoiseSpeed", polymer::property<float>(0.5f) },
            {"u_texCoordScale",      polymer::property<float2>({1.f, 1.f}) }
        };

        texture_handle normal;
        texture_handle thickness;
    };

    POLYMER_SETUP_TYPEID(polymer_pbr_bubble);

    template<class F> void visit_fields(polymer_pbr_bubble & o, F f)
    {
        f("opacity", o.opacity.raw(), range_metadata<float>{ 0.f, 1.f });
        f("double_sided", o.double_sided.raw());
        f("depth_write", o.depth_write.raw());
        f("depth_read", o.depth_read.raw());
        f("cast_shadows", o.cast_shadows);
        f("blend_factor", o.blend_mode.raw());

        for (auto & uniform : o.uniform_table)
        {
            if (auto * val = nonstd::get_if<polymer::property<int>>(&uniform.second))    f(uniform.first.c_str(), (*val).raw());
            if (auto * val = nonstd::get_if<polymer::property<float>>(&uniform.second))  f(uniform.first.c_str(), (*val).raw());
            if (auto * val = nonstd::get_if<polymer::property<float2>>(&uniform.second)) f(uniform.first.c_str(), (*val).raw());
            if (auto * val = nonstd::get_if<polymer::property<float3>>(&uniform.second)) f(uniform.first.c_str(), (*val).raw());
            if (auto * val = nonstd::get_if<polymer::property<float4>>(&uniform.second)) f(uniform.first.c_str(), (*val).raw());
        }

        f("normal_handle", o.normal);
        f("thickness_handle", o.thickness);
        f("program_handle", o.shader, editor_hidden{});

        o.resolve_variants();
    }

    inline void to_json(json & j, const polymer_pbr_bubble & p) {
        visit_fields(const_cast<polymer_pbr_bubble&>(p), [&j](const char * name, auto & field, auto... metadata) {
            j[name] = field;
        });
    }

    inline void from_json(const json & archive, polymer_pbr_bubble & m) {
        visit_fields(m, [&archive](const char * name, auto & field, auto... metadata) {
            try { field = archive.at(name).get<std::remove_reference_t<decltype(field)>>(); }
            catch (const std::exception & e) { log::get()->import_log->info("{} not found in json", e.what()); }
        });
    }

    //////////////////////////////
    //   background materials   //
    //////////////////////////////

    // The scene's sky and IBL backdrop as background-queue draw items (scene_background, filled by gather_frame). Not
    // library materials: they derive from next::base_material only. Raster: cull none, no depth test or write, opaque.

    class hosek_sky_material final : public next::base_material
    {
        shader_handle program{"sky-hosek"};

    public:

        ::detail::HosekSkyRadianceData data;
        float3 sun_direction = {0.f, 1.f, 0.f};
        hosek_sky_material();
        gl_shader & bind(const next::draw_item & item, const next::draw_context & ctx) override;
    };

    class ibl_background_material final : public next::base_material
    {
        shader_handle program{"cubemap"};

    public:

        ibl_background_material();
        gl_shader & bind(const next::draw_item & item, const next::draw_context & ctx) override;   // samples the frame's radiance on unit 19
    };

    template<class F> void visit_subclasses(base_material * p, F f)
    {
        f("polymer_default_material",       dynamic_cast<polymer_default_material *>(p));
        f("polymer_pbr_standard",           dynamic_cast<polymer_pbr_standard *>(p));
        f("polymer_blinn_phong_standard",   dynamic_cast<polymer_blinn_phong_standard *>(p));
        f("polymer_wireframe_material",     dynamic_cast<polymer_wireframe_material *>(p));
        f("polymer_procedural_material",    dynamic_cast<polymer_procedural_material *>(p));
        f("polymer_pbr_bubble",             dynamic_cast<polymer_pbr_bubble *>(p));
    }

}

#endif // end polymer_material_asset_hpp
