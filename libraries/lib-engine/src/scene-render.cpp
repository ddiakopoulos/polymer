#include "polymer-engine/scene-render.hpp"
#include "polymer-gfx-gl/gl-procedural-mesh.hpp"

#include <stdexcept>
#include <string>

using namespace polymer;

// One item per entity with a material and a mesh, with the editor's world formula
inline void gather_item(next::frame_input & frame, base_object & obj)
{
    material_component * material_c = obj.get_component<material_component>();
    mesh_component * mesh_c = obj.get_component<mesh_component>();
    if (!material_c || !mesh_c) return;

    const std::shared_ptr<polymer_material> & material = material_c->material.get();
    if (!material) throw std::runtime_error("[gather_frame] material was not assigned - " + material_c->material.name);
    sync_material_raster(*material);

    const transform_component * xform = obj.get_component<transform_component>();
    next::draw_item item(mesh_c->mesh.get(), *material);
    item.world = xform->get_world_transform().matrix() * make_scaling_matrix(xform->local_scale);
    item.cast_shadow = material_c->cast_shadow;
    item.receive_shadow = material_c->receive_shadow;
    if (!material_c->override_table.table.empty()) item.overrides = std::cref(material_c->override_table);
    frame.items.push_back(item);
}

// Lights, sky and IBL from the whole scene. The last sky and the last IBL in graph order win, as in the old payloads.
// The sun linked to the sky comes first (with the shadow), then the other enabled directional lights in graph order.
inline void gather_environment(next::frame_input & frame, scene & s, const render_view & view)
{
    procedural_skybox_component * sky = nullptr;
    ibl_component * ibl = nullptr;
    for (std::pair<const entity, base_object> & node : s.get_graph().graph_objects)
    {
        base_object & obj = node.second;
        if (procedural_skybox_component * c = obj.get_component<procedural_skybox_component>()) sky = c;
        if (ibl_component * c = obj.get_component<ibl_component>()) ibl = c;

        const point_light_component * point = obj.get_component<point_light_component>();
        if (!point || !point->enabled) continue;
        next::point_light light;
        light.position = point->data.position;
        light.color = point->data.color;
        light.radius = point->data.radius;
        frame.lights.points.push_back(light);
    }
    if (frame.lights.points.size() > 4) throw std::runtime_error("[gather_frame] " + std::to_string(frame.lights.points.size()) + " enabled point lights, at most 4");

    frame.lights.shadow_light = -1;
    const directional_light_component * linked_sun = nullptr;
    if (sky)
    {
        base_object * sun_obj = s.get_object(sky->sun_directional_light);
        linked_sun = sun_obj ? sun_obj->get_component<directional_light_component>() : nullptr;
        if (linked_sun && linked_sun->enabled)
        {
            next::directional_light light;
            light.direction = sky->sky.get_sun_direction();
            light.color = linked_sun->data.color;
            light.intensity = linked_sun->data.intensity;
            frame.lights.directional.push_back(light);
            frame.lights.shadow_light = 0;
        }

        s.background.sky.data = sky->sky.radiance_data();
        s.background.sky.sun_direction = sky->sky.get_sun_direction();
        next::draw_item item(sky->sky.mesh(), s.background.sky);
        item.world = make_translation_matrix(view.eye) * make_scaling_matrix(static_cast<float>(view.far_clip * 0.99));   // the largest unclipped sphere
        frame.items.push_back(item);
    }

    for (std::pair<const entity, base_object> & node : s.get_graph().graph_objects)
    {
        const directional_light_component * directional = node.second.get_component<directional_light_component>();
        if (!directional || !directional->enabled || directional == linked_sun) continue;
        frame.lights.directional.push_back(directional->data);
    }
    if (frame.lights.directional.size() > 4) throw std::runtime_error("[gather_frame] " + std::to_string(frame.lights.directional.size()) + " enabled directional lights, at most 4");

    if (ibl)
    {
        frame.ibl = make_ibl_probe(*ibl);
        if (ibl->force_draw)
        {
            if (!s.background.ibl_cube.has_data()) s.background.ibl_cube = make_cube_mesh();
            next::draw_item item(s.background.ibl_cube, s.background.ibl);
            item.sort_key = 1;
            frame.items.push_back(item);
        }
    }
}

namespace polymer
{
    render_view render_view_from_pose(const transform & pose, const float4x4 & projection)
    {
        render_view view;
        view.view = pose.view_matrix();
        view.projection = projection;
        view.eye = pose.position;
        near_far_clip_from_projection(projection, view.near_clip, view.far_clip);
        return view;
    }

    next::ibl_probe make_ibl_probe(ibl_component & ibl)
    {
        next::ibl_probe probe;
        probe.irradiance = ibl.ibl_irradianceCubemap.get().id();
        probe.radiance = ibl.ibl_radianceCubemap.get().id();
        GLint levels = 0;
        glGetTextureParameteriv(probe.radiance, GL_TEXTURE_IMMUTABLE_LEVELS, &levels);
        probe.radiance_mips = static_cast<uint32_t>(levels);
        return probe;
    }

    next::frame_input gather_frame(scene & s, const render_view & view)
    {
        next::frame_input frame;
        frame.view = view;
        gather_environment(frame, s, view);
        for (std::pair<const entity, base_object> & node : s.get_graph().graph_objects) gather_item(frame, node.second);
        return frame;
    }

    next::frame_input gather_frame(scene & s, const render_view & view, const std::vector<entity> & visible)
    {
        next::frame_input frame;
        frame.view = view;
        gather_environment(frame, s, view);
        for (const entity & e : visible)
        {
            if (base_object * obj = s.get_object(e)) gather_item(frame, *obj);
        }
        return frame;
    }
}
