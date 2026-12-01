#pragma once

#ifndef polymer_editor_shader_gate_hpp
#define polymer_editor_shader_gate_hpp

#include "polymer-gfx-gl/gl-shader-assembly.hpp"
#include "polymer-engine/asset/asset-handle-utils.hpp"
#include "polymer-engine/shader.hpp"
#include "polymer-engine/material.hpp"
#include "polymer-engine/object.hpp"
#include "polymer-engine/scene.hpp"
#include "polymer-core/util/file-io.hpp"

#include "renderer-gate.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <type_traits>
#include <vector>

// The shader gate (RENDERER_REVIEW.md §6, PC3), run by `polymer-scene-editor --shader-gate` once the editor has
// registered every shader: the assembler's rules on fixture files, then the default variant of every registered
// program and every material variant (the define sets of material.cpp's resolve_variants). Prints one line per
// failure and `[shader-gate] N passed, M failed`; true when nothing failed. Before it, the editor's main prints
// shader_gate_json_lines for each tracked scene (print-only, outside the tally). The renderer gate (renderer-gate.hpp)
// runs last, with the gather checks on the scene the editor imported last (pc4-materials), prints its own
// `[shader-gate] renderer: R passed, F failed` and is counted in N and M.

struct shader_gate_tally
{
    uint32_t passed = 0;
    uint32_t failed = 0;
};

inline void shader_gate_check(shader_gate_tally & tally, bool ok, const std::string & what)
{
    if (ok) ++tally.passed;
    else
    {
        ++tally.failed;
        std::printf("[shader-gate] FAIL %s\n", what.c_str());
    }
}

inline void shader_gate_write(const std::filesystem::path & path, const std::string & text)
{
    std::ofstream file(path, std::ios::binary);
    file << text;
}

inline bool shader_gate_throws(const std::vector<std::string> & files, const std::vector<std::string> & dirs, const std::string & expected)
{
    try { assemble_shader_source(files, dirs, {}); }
    catch (const std::exception & e) { return std::string(e.what()).find(expected) != std::string::npos; }
    return false;
}

inline void shader_gate_assembler(shader_gate_tally & tally, const std::filesystem::path & dir)
{
    std::filesystem::create_directories(dir);
    const std::vector<std::string> dirs = {dir.generic_string()};
    const std::string d = dir.generic_string() + "/";
    shader_gate_write(dir / "leaf.glsl", "float leaf() { return 1.0; }\n");
    shader_gate_write(dir / "mid.glsl", "#include \"leaf.glsl\"\nfloat mid() { return leaf(); }\n");
    shader_gate_write(dir / "top.glsl", "#include \"mid.glsl\"\nfloat top() { return mid(); }\n");
    shader_gate_write(dir / "one.glsl", "float one() { return 1.0; }\n");
    shader_gate_write(dir / "two.glsl", "float two() { return 2.0; }\n");
    shader_gate_write(dir / "four.glsl", "#version 450\n#include \"top.glsl\"\n#include \"one.glsl\"\n#include \"two.glsl\"\n#include <leaf.glsl>\nvoid main() {}\n");
    shader_gate_write(dir / "cycle_a.glsl", "#include \"cycle_b.glsl\"\n");
    shader_gate_write(dir / "cycle_b.glsl", "#include \"cycle_a.glsl\"\n");
    shader_gate_write(dir / "comment.glsl", "// #version 999 in a comment is text\n#version 450\nvoid main() {}\n");
    shader_gate_write(dir / "stage_a.glsl", "#version 450\n#include \"one.glsl\"\nvoid main() {}\n");
    shader_gate_write(dir / "stage_b.glsl", "#version 450\n#include \"one.glsl\"\nvoid main() {}\n");
    shader_gate_write(dir / "versions.glsl", "#version 450\n#include \"old.glsl\"\n");
    shader_gate_write(dir / "old.glsl", "#version 330\n");

    try
    {
        const assembled_shader_source four = assemble_shader_source({d + "four.glsl"}, dirs, {"GATE_DEFINE"});
        shader_gate_check(tally, four.files.size() == 6, "four includes, three deep: 6 files read");
        shader_gate_check(tally, four.text.find("float leaf()") != std::string::npos && four.text.find("float leaf()") == four.text.rfind("float leaf()"), "a file included twice appears once");
        shader_gate_check(tally, four.text.rfind("#version 450\n#define GATE_DEFINE\n", 0) == 0, "the version is hoisted and the defines follow it");
        const assembled_shader_source comment = assemble_shader_source({d + "comment.glsl"}, dirs, {});
        shader_gate_check(tally, comment.text.find("// #version 999 in a comment is text") != std::string::npos && comment.text.rfind("#version 450\n", 0) == 0, "a #version in a comment stays text");
        const assembled_shader_source a = assemble_shader_source({d + "stage_a.glsl"}, dirs, {});
        const assembled_shader_source b = assemble_shader_source({d + "stage_b.glsl"}, dirs, {});
        shader_gate_check(tally, a.text.find("float one()") != std::string::npos && b.text.find("float one()") != std::string::npos, "two stages that include one file each get it");
    }
    catch (const std::exception & e) { shader_gate_check(tally, false, std::string("assembler threw: ") + e.what()); }
    shader_gate_check(tally, shader_gate_throws({d + "cycle_a.glsl"}, dirs, "include cycle"), "an include cycle throws, naming the chain");
    shader_gate_check(tally, shader_gate_throws({d + "versions.glsl"}, dirs, "disagrees"), "two #version directives that disagree throw");
    shader_gate_check(tally, shader_gate_throws({d + "missing.glsl"}, dirs, "not found"), "a missing file throws");
}

// Every subset of `optional` added to `required`, compiled as a variant of `program`
inline void shader_gate_variants(shader_gate_tally & tally, const std::string & program, const std::vector<std::string> & required, const std::vector<std::string> & optional)
{
    std::shared_ptr<polymer::gl_shader_asset> asset = polymer::shader_handle(program).get();
    for (uint32_t mask = 0; mask < (1u << optional.size()); ++mask)
    {
        std::vector<std::string> defines = required;
        for (uint32_t i = 0; i < optional.size(); ++i) if (mask & (1u << i)) defines.push_back(optional[i]);
        std::string label = program;
        for (const std::string & define : defines) label += " " + define;
        try { shader_gate_check(tally, asset->get_variant(defines)->shader.handle() != 0, label); }
        catch (const std::exception & e) { shader_gate_check(tally, false, label + ": " + e.what()); }
    }
}

inline std::string shader_gate_json_hash(const nlohmann::json & j)
{
    char hex[16];
    std::snprintf(hex, sizeof(hex), "%08x", polymer::poly_hash_fnv1a(j.dump()));
    return hex;
}

template<typename T>
inline void shader_gate_json_component(std::vector<std::string> & lines, const std::string & prefix, const char * key, polymer::base_object & obj)
{
    if (T * component = obj.get_component<T>()) lines.push_back(prefix + key + " " + shader_gate_json_hash(nlohmann::json(*component)));
}

// One `[shader-gate] json <name> <fnv1a32>` line, sorted, for every material, light, sky and IBL component of the
// imported scene (<scene file>/<entity>/<component>) and for every .material file beside it, as the library loaded
// it (<scene dir>/<file>). It hashes to_json(from_json(x)), not file bytes: PC4's S4 and S12 diff these lines against
// S1's log, so a field or default that stops round-tripping shows. Call it right after the scene's import (an import
// resets the scene and its material library).
inline void shader_gate_json_lines(polymer::scene & the_scene, const std::filesystem::path & scene_path)
{
    std::vector<std::string> lines;
    const std::string scene_file = scene_path.filename().generic_string();
    const nlohmann::json scene_doc = nlohmann::json::parse(polymer::read_file_text(scene_path.string()));
    for (std::pair<const polymer::entity, polymer::base_object> & node : the_scene.get_graph().graph_objects)
    {
        if (!scene_doc.contains(node.first.as_string())) continue;   // the debug mesh manager's entity takes a fresh guid every run
        const std::string prefix = scene_file + "/" + node.first.as_string() + "/";
        shader_gate_json_component<polymer::material_component>(lines, prefix, "@material_component", node.second);
        shader_gate_json_component<polymer::directional_light_component>(lines, prefix, "@directional_light_component", node.second);
        shader_gate_json_component<polymer::point_light_component>(lines, prefix, "@point_light_component", node.second);
        shader_gate_json_component<polymer::procedural_skybox_component>(lines, prefix, "@procedural_skybox_component", node.second);
        shader_gate_json_component<polymer::ibl_component>(lines, prefix, "@cubemap_component", node.second);
    }

    const std::string scene_dir = scene_path.parent_path().filename().generic_string();
    for (const std::filesystem::directory_entry & entry : std::filesystem::directory_iterator(scene_path.parent_path()))
    {
        if (entry.path().extension() != ".material") continue;
        const std::string name = scene_dir + "/" + entry.path().filename().generic_string();
        const std::map<std::string, polymer::material_library::material_instance>::iterator instance = the_scene.mat_library->instances.find(entry.path().stem().string());
        if (instance == the_scene.mat_library->instances.end())
        {
            lines.push_back(name + " not-loaded");
            continue;
        }
        nlohmann::json doc;   // as material_library::export_material writes it
        polymer::visit_subclasses(instance->second.instance.get(), [&doc](const char *, auto * material)
        {
            if (material) doc[std::string("@") + polymer::get_typename<std::remove_pointer_t<decltype(material)>>()] = *material;
        });
        lines.push_back(name + " " + shader_gate_json_hash(doc));
    }

    std::sort(lines.begin(), lines.end());
    for (const std::string & line : lines) std::printf("[shader-gate] json %s\n", line.c_str());
    std::fflush(stdout);
}

inline bool run_shader_gate(const std::filesystem::path & fixture_dir, polymer::scene & fixture_scene)
{
    shader_gate_tally tally;
    shader_gate_assembler(tally, fixture_dir);

    for (polymer::shader_handle & handle : polymer::shader_handle::list())
    {
        try { shader_gate_check(tally, handle.get()->get().handle() != 0, "program " + handle.name); }
        catch (const std::exception & e) { shader_gate_check(tally, false, "program " + handle.name + ": " + e.what()); }
    }

    // The define sets of resolve_variants() in libraries/lib-engine/src/material.cpp: keep them in step
    shader_gate_variants(tally, "phong-forward-lighting", {"ENABLE_SHADOWS", "TWO_CASCADES", "USE_PCF_3X3"}, {"HAS_DIFFUSE_MAP", "HAS_NORMAL_MAP"});
    shader_gate_variants(tally, "pbr-forward-lighting", {"ENABLE_SHADOWS", "TWO_CASCADES", "USE_PCF_3X3", "USE_IMAGE_BASED_LIGHTING"},
                         {"HAS_ALBEDO_MAP", "HAS_ROUGHNESS_MAP", "HAS_METALNESS_MAP", "HAS_NORMAL_MAP", "HAS_OCCLUSION_MAP", "HAS_EMISSIVE_MAP"});
    shader_gate_variants(tally, "bubble-forward-lighting", {"USE_IMAGE_BASED_LIGHTING", "USE_SCREEN_SPACE_REFRACTION"}, {"HAS_NORMAL_MAP", "HAS_THICKNESS_MAP"});

    gfx_gate_tally renderer;
    run_renderer_gate(renderer, polymer::global_asset_dir::get()->get_asset_dir());
    renderer_gate_gather(renderer, fixture_scene, polymer::global_asset_dir::get()->get_asset_dir());
    std::printf("[shader-gate] renderer: %u passed, %u failed\n", renderer.passed, renderer.failed);
    tally.passed += renderer.passed;
    tally.failed += renderer.failed;

    std::printf("[shader-gate] %u passed, %u failed\n", tally.passed, tally.failed);
    std::fflush(stdout);
    return tally.failed == 0;
}

#endif // end polymer_editor_shader_gate_hpp
