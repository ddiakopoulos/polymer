#pragma once

#ifndef polymer_shader_asset_hpp
#define polymer_shader_asset_hpp

#include "polymer-core/util/util.hpp"
#include "polymer-core/util/string-utils.hpp"

#include "polymer-gfx-gl/gl-api.hpp"
#include "polymer-gfx-gl/gl-loaders.hpp"
#include "polymer-gfx-gl/gl-shader-assembly.hpp"

#include "polymer-engine/asset/asset-handle-utils.hpp"

#include <regex>
#include <unordered_map>
#include <chrono>
#include <filesystem>
#include <atomic>

namespace polymer
{
    struct shader_variant
    {
        uint64_t hash;
        std::vector<std::string> defines;
        gl_shader shader;
        bool enabled(const std::string & define) { for (auto & d : defines) if (d == define) return true; return false; }
    };

    // A program from vertex, fragment and optional geometry files in one variant per set of defines. Each stage
    // is assembled on its own (assemble_shader_source: includes resolved against include_dirs, once per stage).
    // The first compile of a variant throws, naming the asset and its defines. poll() recompiles every variant
    // when a file any stage read has changed, and keeps the last good program when a recompile fails.
    class gl_shader_asset
    {
        std::string name;
        std::string vertex_path, fragment_path, geometry_path;
        std::vector<std::string> include_dirs;
        std::unordered_map<uint64_t, std::shared_ptr<shader_variant>> shaders;
        std::unordered_map<std::string, std::filesystem::file_time_type> stamps;   // every file a stage read, at its last compile

        gl_shader compile(const std::vector<std::string> & defines);

    public:

        gl_shader_asset(const std::string & name, const std::string & vertex_path, const std::string & fragment_path,
                        const std::string & geometry_path = "", const std::vector<std::string> & include_dirs = {});
        std::shared_ptr<shader_variant> get_variant(const std::vector<std::string> & defines = {});
        gl_shader & get();                                                  // the variant with no defines
        uint64_t hash(const std::vector<std::string> & defines) const;      // of the defines in order
        bool poll();                                                        // true when it recompiled
    };
}

#endif // end polymer_shader_asset_hpp
