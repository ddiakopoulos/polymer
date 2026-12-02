#pragma once

#ifndef polymer_scene_render_hpp
#define polymer_scene_render_hpp

#include "polymer-engine/scene.hpp"
#include "polymer-engine/renderer/render-frame.hpp"

#include <vector>

// The ECS adapter: a scene's frame for the renderer core (renderer-core.hpp). Not part of the core.
// - Items: every entity with a material_component and a mesh_component, in graph order; world = world pose * local
//   scale; cast_shadow, receive_shadow and the override table (when non-empty) from the component; sort_key 0.
//   Each material is synced first (sync_material_raster, material.hpp): its raster and queue follow its properties.
//   base_object::enabled is ignored. An unassigned material throws.
// - Lights: the sun linked to the sky first, when it is enabled, along sky.get_sun_direction() (no write-back), with
//   shadow_light 0 (else -1); then every other enabled directional light in graph order, along its own direction and
//   without a shadow; then the enabled point lights. More than 4 of either throws.
// - Backgrounds: the sky (sort_key 0) and, with force_draw, the IBL cube (sort_key 1), drawn through scene::background.
// - The frame references meshes, materials and override tables in the scene and its asset tables: no asset-table or ECS
//   writes between gather_frame and the return of render().

namespace polymer
{
    render_view render_view_from_pose(const transform & pose, const float4x4 & projection);   // view_data's arithmetic
    next::ibl_probe make_ibl_probe(ibl_component & ibl);
    next::frame_input gather_frame(scene & s, const render_view & view);
    next::frame_input gather_frame(scene & s, const render_view & view, const std::vector<entity> & visible);   // items from `visible` only
}

#endif // end polymer_scene_render_hpp
