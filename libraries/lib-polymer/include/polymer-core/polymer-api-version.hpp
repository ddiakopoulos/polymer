#pragma once

#ifndef polymer_api_version_hpp
#define polymer_api_version_hpp

// The API version clients build against. Bump it in every commit a client must have: a
// breaking change (renamed or removed types, changed signatures or behavior a client relies
// on), or an addition a client starts to use (a new header, symbol or behavior). Land it
// together with the matching client change. Additions no client uses yet keep it.
// plotter-2024 checks it at configure time (CMakeLists.txt parses the #define below)
// and at compile time (static_assert in src/main.cpp).
// History: 2 = polymer-gfx-gl/gl-debug.hpp (runtime GL debug output).
//          3 = polymer_app::main_loop swaps the main window (clients drop glfwSwapBuffers from on_draw);
//              parse_app_args (--gl-debug, --frames, --capture).
//          4 = polymer-gfx-gl/gl-gpu-timestamps.hpp (nestable GL_TIMESTAMP scopes).
//          5 = polymer-gfx-gl/gl-shader-assembly.hpp (per-stage include assembly); gl_shader_monitor polls on the
//              caller's thread (poll(), default constructor) and a shader's first compile throws.
//          6 = clients include assets/shaders/lib/tonemap.glsl and lib/hash.glsl (added by X1; first client: plotter sand_dunes).
//          7 = core-DSA gl_buffer/gl_mesh (one index buffer: draw_elements(instances), no submesh index; set_elements honors
//              usage, no quad overload); make_mesh_from_geometry uploads color as vec4 at location 2;
//              update_mesh_from_geometry; removed setup_cube, gl_cubemap_capture (gl-camera-utils.hpp), dispatch_group_size,
//              gl_query_object, particle trail; GL_EXT_direct_state_access no longer required.
//          8 = gfx-gl primitives: gl_texture_2d::allocate, gl_texture_2d_array, gl_sampler (setup, set_compare,
//              set_border_color), gl_shader_compute float3/int2/float4x4 uniforms; gl-render-target.hpp (gl_render_target,
//              render_view, output_target, draw_fullscreen_triangle); gl-render-state.hpp (raster_state, apply_raster_state,
//              gl_state_snapshot, capture_gl_state, restore_gl_state). Additive.
//          9 = renderer core: pbr_renderer::render(frame_input, renderer_settings, output_target), base_material::bind,
//              gather_frame; old pbr_renderer, render_payload, render_component removed; scene::reset(bool). Headers
//              renderer/renderer-pbr.hpp, base-material.hpp, render-frame.hpp, frame-uniforms.hpp, uniform-override.hpp,
//              scene-render.hpp; the asset-side material base is polymer_material.
//          10 = gl-post-chain.hpp (post_chain, post_pass, post_context, display_transform, tonemap_operator); gl_unreal_bloom
//              is an HDR post_pass without exposure, gamma or tonemap; gl-post-processing.hpp (gl_effect_composer,
//              gl_post_pass) removed; renderer_settings.display / hdr_passes / display_passes replace .tonemap and render()
//              presents into out.rect.
//          11 = renderer/unlit-material.hpp (unlit_material: vec4 vertex colour x item colour, point_size; renderer/unlit_vert.glsl,
//              unlit_frag.glsl); renderer-debug.hpp is the ECS-free debug_draw batch (line, box, obb, frustum, submit, clear;
//              aabb_corners, obb_corners, frustum_corners): global_debug_mesh_manager, the debug-renderer and unlit-vertex-color
//              programs and their shaders are removed.
//          12 = gl_renderable_grid writes window depth (0.5 z_ndc + 0.5) and takes units_per_meter; draw() sets alpha blending
//              with depth writes off and restores the caller's blend state, depth mask, program and VAO (it used to leave
//              the blend state to the caller and unbind program and VAO); DSA VAO; renderer/grid-draw.hpp make_grid_draw.
//          13 = shadow_settings::fit (shadow_fit::cascades, bounds), bounds (aabb_3d) and polygon_offset; fit_shadow_bounds
//              (shadow-cascades.hpp): one orthographic layer fitted to a caller box; every caster is drawn with cull none
//              and the polygon offset (it was front-face culled). First clients: plotter geom_tile and curve_relief.
//          14 = polymer-gfx-gl/gl-heightfield-lighting.hpp (gl_heightfield_lighting: a heightfield's two-limb sun shadow,
//              sky visibility and direct sun; shaders/heightfield/hf_shadow_comp.glsl, hf_light_comp.glsl) and
//              shaders/lib/heightfield.glsl (hf_sample_cubic, hf_light_at, hf_sun_share, hf_sky_and_bounce). Additive.
//              First client: plotter sand_dunes.
//          15 = polymer-gfx-gl/gl-physical-atmosphere.hpp (gl_physical_atmosphere: a physical sky's frame (sun at the
//              ground, multiple scattering, L1 SH sky irradiance, analytic exposure) in one cached compute dispatch,
//              shaders/atmosphere/atmosphere_frame_comp.glsl, read as a uniform block) and shaders/lib/atmosphere.glsl
//              (atmosphere_frame, sun_transmittance, multiple_scattering, sky_radiance, through_air, sky_irradiance).
//              Additive. First client: plotter sand_dunes.
//          16 = colormap.hpp: get_parula_color / colormap_t::ml_parula and get_magma_color / colormap_t::mpl_magma
//              return their own LUTs (each returned the other's data); clients that swapped the two labels drop the swap.
#define POLYMER_API_VERSION 16

#endif // end polymer_api_version_hpp
