#include "polymer-engine/shader.hpp"

using namespace polymer;

inline std::filesystem::file_time_type shader_file_stamp(const std::string & path)
{
    std::error_code ec;
    const std::filesystem::file_time_type stamp = std::filesystem::last_write_time(path, ec);
    return ec ? std::filesystem::file_time_type::min() : stamp;
}

inline std::string joined_defines(const std::vector<std::string> & defines)
{
    std::string joined;
    for (const std::string & define : defines) joined += (joined.empty() ? "" : " ") + define;
    return joined;
}

gl_shader_asset::gl_shader_asset(const std::string & n, const std::string & v, const std::string & f, const std::string & g, const std::vector<std::string> & inc)
    : name(n), vertex_path(v), fragment_path(f), geometry_path(g), include_dirs(inc)
{
    for (const std::string & path : {v, f, g})
    {
        if (!path.empty() && !std::filesystem::exists(path)) throw std::runtime_error("shader " + name + ": no file " + path);
    }
}

uint64_t gl_shader_asset::hash(const std::vector<std::string> & defines) const
{
    std::string joined;
    for (const std::string & define : defines) joined += define + "\n";
    return poly_hash_fnv1a(joined);
}

gl_shader gl_shader_asset::compile(const std::vector<std::string> & defines)
{
    const assembled_shader_source vertex = assemble_shader_source({vertex_path}, include_dirs, defines);
    const assembled_shader_source fragment = assemble_shader_source({fragment_path}, include_dirs, defines);
    std::vector<std::string> files = vertex.files;
    files.insert(files.end(), fragment.files.begin(), fragment.files.end());

    gl_shader program;
    if (geometry_path.empty()) program = gl_shader(vertex.text, fragment.text);
    else
    {
        const assembled_shader_source geometry = assemble_shader_source({geometry_path}, include_dirs, defines);
        files.insert(files.end(), geometry.files.begin(), geometry.files.end());
        program = gl_shader(vertex.text, fragment.text, geometry.text);
    }
    for (const std::string & file : files) if (stamps.find(file) == stamps.end()) stamps[file] = shader_file_stamp(file);
    check_sampler_budget(program.handle(), name + " [" + joined_defines(defines) + "]");
    return program;
}

std::shared_ptr<shader_variant> gl_shader_asset::get_variant(const std::vector<std::string> & defines)
{
    const uint64_t key = hash(defines);
    const std::unordered_map<uint64_t, std::shared_ptr<shader_variant>>::iterator found = shaders.find(key);
    if (found != shaders.end()) return found->second;

    std::shared_ptr<shader_variant> variant = std::make_shared<shader_variant>();
    try
    {
        variant->shader = compile(defines);
    }
    catch (const std::exception & e)
    {
        throw std::runtime_error("shader " + name + " [" + joined_defines(defines) + "]: " + e.what());
    }
    variant->defines = defines;
    variant->hash = key;
    shaders[key] = variant;
    return variant;
}

gl_shader & gl_shader_asset::get()
{
    return get_variant({})->shader;
}

bool gl_shader_asset::poll()
{
    // New stamps are recorded before compiling, so a file that fails is retried only once it changes again
    bool changed = false;
    for (std::pair<const std::string, std::filesystem::file_time_type> & stamp : stamps)
    {
        const std::filesystem::file_time_type now = shader_file_stamp(stamp.first);
        if (now != stamp.second)
        {
            stamp.second = now;
            changed = true;
        }
    }
    if (!changed) return false;

    for (std::pair<const uint64_t, std::shared_ptr<shader_variant>> & entry : shaders)
    {
        try
        {
            entry.second->shader = compile(entry.second->defines);
            std::cout << "[shader] recompiled " << name << " [" << joined_defines(entry.second->defines) << "]" << std::endl;
        }
        catch (const std::exception & e)
        {
            std::cout << "[shader] recompile FAILED " << name << " [" << joined_defines(entry.second->defines) << "]: " << e.what() << std::endl;
        }
    }
    return true;
}
