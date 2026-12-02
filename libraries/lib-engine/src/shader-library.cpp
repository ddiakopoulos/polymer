#include "polymer-engine/shader-library.hpp"
#include "polymer-engine/asset/asset-handle-utils.hpp"

using namespace polymer;

void gl_shader_monitor::add(const std::string & name, std::shared_ptr<gl_shader_asset> asset)
{
    assets[name] = asset;
    create_handle_for_asset(name.c_str(), std::move(asset));
}

void gl_shader_monitor::watch(const std::string & name, const std::string & vert_path, const std::string & frag_path)
{
    add(name, std::make_shared<gl_shader_asset>(name, vert_path, frag_path));
}

void gl_shader_monitor::watch(const std::string & name, const std::string & vert_path, const std::string & frag_path, const std::string & include_path)
{
    add(name, std::make_shared<gl_shader_asset>(name, vert_path, frag_path, "", std::vector<std::string>{include_path}));
}

void gl_shader_monitor::watch(const std::string & name, const std::string & vert_path, const std::string & frag_path, const std::vector<std::string> & include_dirs)
{
    add(name, std::make_shared<gl_shader_asset>(name, vert_path, frag_path, "", include_dirs));
}

void gl_shader_monitor::watch(const std::string & name, const std::string & vert_path, const std::string & frag_path, const std::string & geom_path, const std::string & include_path)
{
    add(name, std::make_shared<gl_shader_asset>(name, vert_path, frag_path, geom_path, std::vector<std::string>{include_path}));
}

void gl_shader_monitor::poll()
{
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    if (now - last_poll < std::chrono::milliseconds(250)) return;
    last_poll = now;
    for (std::pair<const std::string, std::shared_ptr<gl_shader_asset>> & asset : assets) asset.second->poll();
}
