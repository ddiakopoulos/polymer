#pragma once

#ifndef polymer_gl_debug_hpp
#define polymer_gl_debug_hpp

#include "polymer-gfx-gl/gl-api.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <tuple>

// Runtime GL debug output (KHR_debug), usable in Release builds. A client sets
// get_gl_debug_config().enabled before it creates its first window, because the debug-context
// hint is read when a window is created; Debug builds always enable it. Errors are counted and
// each distinct message is printed once as a "[gl] error ..." line; medium and high severity
// messages of other types print as "[gl] warning ...". A "[gl] debug summary" line is printed once
// at process exit (std::atexit), so it also appears when a client ends with std::exit.

namespace polymer
{
    struct gl_debug_config
    {
        bool enabled = false;
    };

    struct gl_debug_stats
    {
        uint32_t errors = 0;
        uint32_t warnings = 0;
        bool summary_registered = false;
        // Already printed: (source, type, id, text). The text is part of the key because drivers reuse one id
        // for every error of a kind (NVIDIA reports GL_INVALID_OPERATION as id 1282 whatever the call).
        std::set<std::tuple<GLenum, GLenum, GLuint, std::string>> printed;
    };

    // Singletons: one instance shared by every translation unit.
    inline gl_debug_config & get_gl_debug_config() { static gl_debug_config config; return config; }
    inline gl_debug_stats & get_gl_debug_stats() { static gl_debug_stats stats; return stats; }

    inline const char * gl_debug_source_name(GLenum source)
    {
        switch (source)
        {
        case GL_DEBUG_SOURCE_API: return "API";
        case GL_DEBUG_SOURCE_WINDOW_SYSTEM: return "WINDOW_SYSTEM";
        case GL_DEBUG_SOURCE_SHADER_COMPILER: return "SHADER_COMPILER";
        case GL_DEBUG_SOURCE_THIRD_PARTY: return "THIRD_PARTY";
        case GL_DEBUG_SOURCE_APPLICATION: return "APPLICATION";
        default: return "OTHER";
        }
    }

    inline const char * gl_debug_type_name(GLenum type)
    {
        switch (type)
        {
        case GL_DEBUG_TYPE_ERROR: return "ERROR";
        case GL_DEBUG_TYPE_DEPRECATED_BEHAVIOR: return "DEPRECATION";
        case GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR: return "UNDEFINED_BEHAVIOR";
        case GL_DEBUG_TYPE_PORTABILITY: return "PORTABILITY";
        case GL_DEBUG_TYPE_PERFORMANCE: return "PERFORMANCE";
        default: return "OTHER";
        }
    }

    inline const char * gl_debug_severity_name(GLenum severity)
    {
        switch (severity)
        {
        case GL_DEBUG_SEVERITY_HIGH: return "HIGH";
        case GL_DEBUG_SEVERITY_MEDIUM: return "MEDIUM";
        case GL_DEBUG_SEVERITY_LOW: return "LOW";
        default: return "NOTIFICATION";
        }
    }

    inline void __stdcall gl_debug_output_callback(GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei, const GLchar * message, const void *)
    {
        const bool error = (type == GL_DEBUG_TYPE_ERROR);
        if (!error && severity != GL_DEBUG_SEVERITY_HIGH && severity != GL_DEBUG_SEVERITY_MEDIUM) return;

        gl_debug_stats & stats = get_gl_debug_stats();
        if (error) ++stats.errors;
        else ++stats.warnings;

        if (stats.printed.insert(std::make_tuple(source, type, id, std::string(message))).second)
        {
            printf("[gl] %s %s %s %s id=%u: %s\n", error ? "error" : "warning", gl_debug_source_name(source),
                gl_debug_type_name(type), gl_debug_severity_name(severity), id, message);
            fflush(stdout);
        }
    }

    inline void print_gl_debug_summary()
    {
        const gl_debug_stats & stats = get_gl_debug_stats();
        printf("[gl] debug summary: errors=%u warnings=%u distinct=%zu\n", stats.errors, stats.warnings, stats.printed.size());
        fflush(stdout);
    }

    // Call with the new context current. Synchronous output makes a message's call stack the one that caused it.
    inline void install_gl_debug_output()
    {
        glEnable(GL_DEBUG_OUTPUT);
        glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        glDebugMessageCallback(&gl_debug_output_callback, nullptr);
        gl_debug_stats & stats = get_gl_debug_stats();   // constructed before the atexit registration, so it outlives the handler
        if (!stats.summary_registered)
        {
            stats.summary_registered = true;
            std::atexit(&print_gl_debug_summary);
        }
        GLint flags = 0;
        glGetIntegerv(GL_CONTEXT_FLAGS, &flags);
        printf("[gl] debug output on (debug context: %s)\n", (flags & GL_CONTEXT_FLAG_DEBUG_BIT) ? "yes" : "no");
        fflush(stdout);
    }
}

#endif // end polymer_gl_debug_hpp
