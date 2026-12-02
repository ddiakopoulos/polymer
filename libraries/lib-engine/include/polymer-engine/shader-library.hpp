#pragma once

#ifndef polymer_shader_library_hpp
#define polymer_shader_library_hpp

#include "polymer-gfx-gl/gl-api.hpp"
#include "polymer-gfx-gl/gl-loaders.hpp"

#include "polymer-core/util/util.hpp"
#include "polymer-core/util/string-utils.hpp"

#include "polymer-engine/shader.hpp"

#include <regex>
#include <unordered_map>
#include <chrono>
#include <filesystem>
#include <atomic>

using namespace std::filesystem;
using namespace std::chrono;

namespace polymer 
{
    // The registry of shader assets, each also reachable by name through shader_handle. poll() on the gl thread
    // (once a frame is fine: it looks at the files at most every 250 ms) recompiles the assets whose files changed.
    class gl_shader_monitor
    {
        std::unordered_map<std::string, std::shared_ptr<gl_shader_asset>> assets;
        std::chrono::steady_clock::time_point last_poll;

        void add(const std::string & name, std::shared_ptr<gl_shader_asset> asset);

    public:

        void poll();

        // Watch vertex and fragment (no #includes)
        void watch(const std::string & name, const std::string & vert_path, const std::string & frag_path);

        // Watch vertex and fragment with #includes resolved in include_path
        void watch(const std::string & name, const std::string & vert_path, const std::string & frag_path, const std::string & include_path);

        // Watch vertex and fragment with #includes resolved in include_dirs (the first hit wins)
        void watch(const std::string & name, const std::string & vert_path, const std::string & frag_path, const std::vector<std::string> & include_dirs);

        // Watch vertex and fragment and geometry with #includes resolved in include_path
        void watch(const std::string & name, const std::string & vert_path, const std::string & frag_path, const std::string & geom_path, const std::string & include_path);
    };
}

#endif // end polymer_shader_library_hpp
