#pragma once

#ifndef polymer_gl_shader_assembly_hpp
#define polymer_gl_shader_assembly_hpp

#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

// One shader stage's translation unit, assembled from its files:
// - `#include "x"` / `#include <x>` resolve against include_dirs in order (the first hit wins);
// - a file is included once per stage (a repeat adds nothing), and an include that is already on the include
//   stack throws, naming the chain; two stages that include the same file each get it;
// - the first `#version` directive (its first token, not a comment) is hoisted, the defines follow it, and
//   two directives that disagree throw;
// - `#line <n> <k>` markers keep compiler messages pointing at the right line of files[k - 1].
// With no #version and no defines there is no prelude. A missing or empty file throws.
struct assembled_shader_source
{
    std::string text;
    std::vector<std::string> files;    // every file read, in first-read order (canonical, '/' separated)
};

inline std::string read_shader_source_file(const std::filesystem::path & path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("shader file not found: " + path.generic_string());
    std::stringstream buffer;
    buffer << file.rdbuf();
    std::string text = buffer.str();
    std::string stripped;
    stripped.reserve(text.size());
    for (const char c : text) if (c != '\r') stripped += c;
    if (stripped.find_first_not_of(" \t\n") == std::string::npos) throw std::runtime_error("shader file is empty: " + path.generic_string());
    return stripped;
}

// When `line` is the preprocessor directive `name` (`#name` or `# name` as its first token), the text after it
inline bool shader_directive(const std::string & line, const std::string & name, std::string & rest)
{
    size_t i = line.find_first_not_of(" \t");
    if (i == std::string::npos || line[i] != '#') return false;
    i = line.find_first_not_of(" \t", i + 1);
    if (i == std::string::npos || line.compare(i, name.size(), name) != 0) return false;
    const size_t after = i + name.size();
    if (after < line.size() && line[after] != ' ' && line[after] != '\t') return false;
    rest = after < line.size() ? line.substr(after) : std::string();
    return true;
}

struct shader_assembly
{
    std::vector<std::string> include_dirs;
    std::vector<std::string> files;     // canonical paths; the #line source index of files[k] is k + 1
    std::vector<std::string> stack;     // the include chain being expanded
    std::string version;
    std::string body;
};

inline void append_shader_file(shader_assembly & assembly, const std::filesystem::path & path)
{
    const std::string canonical = std::filesystem::weakly_canonical(path).generic_string();
    for (size_t i = 0; i < assembly.stack.size(); ++i)
    {
        if (assembly.stack[i] != canonical) continue;
        std::string chain;
        for (size_t j = i; j < assembly.stack.size(); ++j) chain += assembly.stack[j] + " -> ";
        throw std::runtime_error("include cycle: " + chain + canonical);
    }
    for (const std::string & seen : assembly.files) if (seen == canonical) return;   // included once per stage

    const std::string source = read_shader_source_file(path);
    assembly.files.push_back(canonical);
    const size_t index = assembly.files.size();
    assembly.stack.push_back(canonical);
    assembly.body += "#line 1 " + std::to_string(index) + "\n";

    std::istringstream lines(source);
    std::string line;
    size_t number = 0;
    while (std::getline(lines, line))
    {
        ++number;
        std::string rest;
        if (shader_directive(line, "version", rest))
        {
            const std::string directive = "#version" + rest;
            if (assembly.version.empty()) assembly.version = directive;
            else if (assembly.version != directive) throw std::runtime_error(canonical + ":" + std::to_string(number) + ": " + directive + " disagrees with " + assembly.version);
            assembly.body += "\n";
        }
        else if (shader_directive(line, "include", rest))
        {
            const size_t open = rest.find_first_of("\"<");
            const size_t close = open == std::string::npos ? std::string::npos : rest.find_first_of("\">", open + 1);
            if (close == std::string::npos) throw std::runtime_error(canonical + ":" + std::to_string(number) + ": malformed #include");
            const std::string name = rest.substr(open + 1, close - open - 1);
            std::filesystem::path found;
            for (const std::string & dir : assembly.include_dirs)
            {
                const std::filesystem::path candidate = std::filesystem::path(dir) / name;
                if (std::filesystem::exists(candidate)) { found = candidate; break; }
            }
            if (found.empty())
            {
                std::string searched;
                for (const std::string & dir : assembly.include_dirs) searched += (searched.empty() ? "" : ", ") + dir;
                throw std::runtime_error(canonical + ":" + std::to_string(number) + ": cannot find \"" + name + "\" (searched: " + searched + ")");
            }
            append_shader_file(assembly, found);
            assembly.body += "#line " + std::to_string(number + 1) + " " + std::to_string(index) + "\n";
        }
        else assembly.body += line + "\n";
    }
    assembly.stack.pop_back();
}

inline assembled_shader_source assemble_shader_source(const std::vector<std::string> & stage_files, const std::vector<std::string> & include_dirs, const std::vector<std::string> & defines)
{
    shader_assembly assembly;
    assembly.include_dirs = include_dirs;
    for (const std::string & file : stage_files) append_shader_file(assembly, file);

    assembled_shader_source result;
    if (!assembly.version.empty()) result.text += assembly.version + "\n";
    for (const std::string & define : defines) result.text += "#define " + define + "\n";
    result.text += assembly.body;
    result.files = assembly.files;
    return result;
}

#endif // end polymer_gl_shader_assembly_hpp
