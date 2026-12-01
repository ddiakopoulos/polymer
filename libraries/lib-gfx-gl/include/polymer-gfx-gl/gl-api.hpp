#pragma once

#ifndef polymer_gl_api_hpp
#define polymer_gl_api_hpp

#include "polymer-core/util/util.hpp"

#if defined(POLYMER_PLATFORM_WINDOWS)
    #define GL_GLEXT_PROTOTYPES
    #include "glad/glad.h"
    #pragma warning(push)
    #pragma warning(disable : 4800)
#endif

#include <cassert>
#include <map>
#include <unordered_map>
#include <string>
#include <vector>
#include <fstream>

namespace
{
    inline void has_gl_extension(std::vector<std::pair<std::string, bool>> & extension_list)
    {
        int numExtensions = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &numExtensions);

        // Loop through all extensions
        for (int i = 0; i < numExtensions; ++i)
        {
            auto * ext = reinterpret_cast<const char *>(glGetStringi(GL_EXTENSIONS, i));
            for (auto & requiredExt : extension_list)
            {
                if (requiredExt.first == ext) requiredExt.second = true;
            }
        }
    }

    inline void compile_shader(GLuint program, GLenum type, const char * source)
    {
        GLuint shader = glCreateShader(type);
        glShaderSource(shader, 1, &source, nullptr);
        glCompileShader(shader);

        GLint status, length;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &status);

        if (status == GL_FALSE)
        {
            glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
            std::vector<GLchar> buffer(length);
            glGetShaderInfoLog(shader, (GLsizei)buffer.size(), nullptr, buffer.data());
            glDeleteShader(shader);
            std::cerr << "GL Compile Error: " << buffer.data() << std::endl;
            throw std::runtime_error("GLSL Compile Failure");
        }

        glAttachShader(program, shader);
        glDeleteShader(shader);
    }

    inline void gl_check_error(const char * file, int32_t line)
    {
#if defined(_DEBUG) || defined(DEBUG)
        // glGetError returns one flag per call; drain them all so the next check starts clean
        for (GLenum error = glGetError(); error != GL_NO_ERROR; error = glGetError())
        {
            const char * errorStr = 0;
            switch (error)
            {
            case GL_INVALID_ENUM: errorStr = "GL_INVALID_ENUM"; break;
            case GL_INVALID_VALUE: errorStr = "GL_INVALID_VALUE"; break;
            case GL_INVALID_OPERATION: errorStr = "GL_INVALID_OPERATION"; break;
            case GL_OUT_OF_MEMORY: errorStr = "GL_OUT_OF_MEMORY"; break;
            default: errorStr = "unknown error"; break;
            }
            printf("GL error : %s, line %d : %s\n", file, line, errorStr);
        }
#endif
    }

    inline size_t gl_size_bytes(GLenum type)
    {
        switch (type)
        {
        case GL_UNSIGNED_BYTE: return sizeof(uint8_t);
        case GL_UNSIGNED_SHORT: return sizeof(uint16_t);
        case GL_UNSIGNED_INT: return sizeof(uint32_t);
        default: throw std::logic_error("unknown element type"); break;
        }
    }
}

inline bool is_gl_sampler_type(GLenum type)
{
    switch (type)
    {
        case GL_SAMPLER_1D: case GL_SAMPLER_2D: case GL_SAMPLER_3D: case GL_SAMPLER_CUBE:
        case GL_SAMPLER_1D_SHADOW: case GL_SAMPLER_2D_SHADOW: case GL_SAMPLER_1D_ARRAY: case GL_SAMPLER_2D_ARRAY:
        case GL_SAMPLER_1D_ARRAY_SHADOW: case GL_SAMPLER_2D_ARRAY_SHADOW: case GL_SAMPLER_2D_MULTISAMPLE: case GL_SAMPLER_2D_MULTISAMPLE_ARRAY:
        case GL_SAMPLER_CUBE_SHADOW: case GL_SAMPLER_BUFFER: case GL_SAMPLER_2D_RECT: case GL_SAMPLER_2D_RECT_SHADOW:
        case GL_SAMPLER_CUBE_MAP_ARRAY: case GL_SAMPLER_CUBE_MAP_ARRAY_SHADOW:
        case GL_INT_SAMPLER_1D: case GL_INT_SAMPLER_2D: case GL_INT_SAMPLER_3D: case GL_INT_SAMPLER_CUBE:
        case GL_INT_SAMPLER_1D_ARRAY: case GL_INT_SAMPLER_2D_ARRAY: case GL_INT_SAMPLER_2D_MULTISAMPLE: case GL_INT_SAMPLER_2D_MULTISAMPLE_ARRAY:
        case GL_INT_SAMPLER_BUFFER: case GL_INT_SAMPLER_2D_RECT: case GL_INT_SAMPLER_CUBE_MAP_ARRAY:
        case GL_UNSIGNED_INT_SAMPLER_1D: case GL_UNSIGNED_INT_SAMPLER_2D: case GL_UNSIGNED_INT_SAMPLER_3D: case GL_UNSIGNED_INT_SAMPLER_CUBE:
        case GL_UNSIGNED_INT_SAMPLER_1D_ARRAY: case GL_UNSIGNED_INT_SAMPLER_2D_ARRAY: case GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE: case GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE_ARRAY:
        case GL_UNSIGNED_INT_SAMPLER_BUFFER: case GL_UNSIGNED_INT_SAMPLER_2D_RECT: case GL_UNSIGNED_INT_SAMPLER_CUBE_MAP_ARRAY:
            return true;
        default: return false;
    }
}

// The renderer core's texture-unit contract for a linked program: every active sampler uniform (an array counts its size)
// is counted by the unit it holds, which right after linking is its layout binding or 0. Units 16-22 belong to the
// frame; any other unit is a material unit. Throws std::runtime_error, naming `label`, when more than 16 material samplers
// are active, a unit is at or past GL_MAX_TEXTURE_IMAGE_UNITS, or the total exceeds GL_MAX_TEXTURE_IMAGE_UNITS.
inline void check_sampler_budget(GLuint program, const std::string & label)
{
    GLint max_units = 0;
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &max_units);
    GLint count = 0, max_length = 0;
    glGetProgramiv(program, GL_ACTIVE_UNIFORMS, &count);
    glGetProgramiv(program, GL_ACTIVE_UNIFORM_MAX_LENGTH, &max_length);

    uint32_t material = 0, total = 0;
    std::vector<GLchar> buffer(static_cast<size_t>(std::max(max_length, 1)));
    for (GLuint i = 0; i < static_cast<GLuint>(count); ++i)
    {
        GLsizei length = 0;
        GLint size = 0;
        GLenum type = 0;
        glGetActiveUniform(program, i, static_cast<GLsizei>(buffer.size()), &length, &size, &type, buffer.data());
        if (!is_gl_sampler_type(type)) continue;

        std::string base(buffer.data(), static_cast<size_t>(length));
        if (size > 1 && base.size() > 3 && base.compare(base.size() - 3, 3, "[0]") == 0) base.resize(base.size() - 3);
        for (GLint k = 0; k < size; ++k)
        {
            const std::string element = size > 1 ? base + "[" + std::to_string(k) + "]" : base;
            GLint unit = 0;
            glGetUniformiv(program, glGetUniformLocation(program, element.c_str()), &unit);
            if (unit < 0 || unit >= max_units) throw std::runtime_error("sampler budget: " + label + ": " + element + " is on unit " + std::to_string(unit) + ", GL_MAX_TEXTURE_IMAGE_UNITS is " + std::to_string(max_units));
            if (unit < 16 || unit > 22) ++material;
            ++total;
        }
    }
    if (material > 16) throw std::runtime_error("sampler budget: " + label + ": " + std::to_string(material) + " material samplers, at most 16 (units 0-15)");
    if (total > static_cast<uint32_t>(max_units)) throw std::runtime_error("sampler budget: " + label + ": " + std::to_string(total) + " samplers, GL_MAX_TEXTURE_IMAGE_UNITS is " + std::to_string(max_units));
}

// operator GLuint and id() create the object on first use (a validity check allocates); operator = (GLuint &) adopts ownership of the name.
template<typename factory_t>
class gl_handle
{
    mutable GLuint handle{ 0 };
public:
    gl_handle() {}
    gl_handle(GLuint h) : handle(h) {}
    ~gl_handle() { if (handle) { factory_t::destroy(handle); handle = 0; } }
    gl_handle(const gl_handle & r) = delete;
    gl_handle & operator = (gl_handle & r) = delete;
    gl_handle & operator = (gl_handle && r) { if (this != &r) { if (handle) factory_t::destroy(handle); handle = r.handle; r.handle = 0; } return *this; }
    gl_handle(gl_handle && r) { handle = r.handle; r.handle = 0; }
    operator GLuint () const { if (!handle) factory_t::create(handle); return handle; }
    gl_handle & operator = (GLuint & other) { if (handle && handle != other) factory_t::destroy(handle); handle = other; return *this; } // assumes ownership
    GLuint id() const { if (!handle) factory_t::create(handle); return handle; };
};

struct gl_buffer_factory { static void create(GLuint & x) { glCreateBuffers(1, &x); }; static void destroy(GLuint x) { glDeleteBuffers(1, &x); }; };
struct gl_texture_2d_factory { static void create(GLuint & x) { glCreateTextures(GL_TEXTURE_2D, 1, &x); }; static void destroy(GLuint x) { glDeleteTextures(1, &x); }; };
struct gl_texture_3d_factory { static void create(GLuint & x) { glCreateTextures(GL_TEXTURE_3D, 1, &x); }; static void destroy(GLuint x) { glDeleteTextures(1, &x); }; };
struct gl_texture_cube_factory { static void create(GLuint & x) { glCreateTextures(GL_TEXTURE_CUBE_MAP, 1, &x); }; static void destroy(GLuint x) { glDeleteTextures(1, &x); }; };
struct gl_vertex_array_factory { static void create(GLuint & x) { glCreateVertexArrays(1, &x); }; static void destroy(GLuint x) { glDeleteVertexArrays(1, &x); }; };
struct gl_renderbuffer_factory { static void create(GLuint & x) { glCreateRenderbuffers(1, &x); }; static void destroy(GLuint x) { glDeleteRenderbuffers(1, &x); }; };
struct gl_framebuffer_factory { static void create(GLuint & x) { glCreateFramebuffers(1, &x); }; static void destroy(GLuint x) { glDeleteFramebuffers(1, &x); }; };
struct gl_sampler_factory { static void create(GLuint & x) { glCreateSamplers(1, &x); }; static void destroy(GLuint x) { glDeleteSamplers(1, &x); }; };
struct gl_transform_feedback_factory { static void create(GLuint & x) { glCreateTransformFeedbacks(1, &x); }; static void destroy(GLuint x) { glDeleteTransformFeedbacks(1, &x); }; };

typedef gl_handle<gl_buffer_factory> gl_buffer_object;
typedef gl_handle<gl_texture_2d_factory> gl_texture_2d_object;
typedef gl_handle<gl_texture_3d_factory> gl_texture_3d_object;
typedef gl_handle<gl_texture_cube_factory> gl_texture_cube_object;
typedef gl_handle<gl_vertex_array_factory> gl_vertex_array_object;
typedef gl_handle<gl_renderbuffer_factory> gl_renderbuffer_object;
typedef gl_handle<gl_framebuffer_factory> gl_framebuffer_object;
typedef gl_handle<gl_sampler_factory> gl_sampler_object;
typedef gl_handle<gl_transform_feedback_factory> gl_transform_feedback_object;

//////////////////////
//   buffer types   //
//////////////////////

struct gl_buffer : public gl_buffer_object
{
    GLsizeiptr size{ 0 };
    gl_buffer() = default;
    void set_buffer_data(const GLsizeiptr s, const GLvoid * data, const GLenum usage) { this->size = s; glNamedBufferData(*this, size, data, usage);  }
    void set_buffer_data(const std::vector<GLubyte> & bytes, const GLenum usage) { set_buffer_data(bytes.size(), bytes.data(), usage); }
    void set_buffer_sub_data(const GLsizeiptr s, const GLintptr offset, const GLvoid * data) { glNamedBufferSubData(*this, offset, s, data);  }
    void set_buffer_sub_data(const std::vector<GLubyte> & bytes, const GLintptr offset, const GLenum usage) { set_buffer_sub_data(bytes.size(), offset, bytes.data()); }
};

struct gl_renderbuffer : public gl_renderbuffer_object
{
    float width{ 0 }, height{ 0 };
    gl_renderbuffer() {}
    gl_renderbuffer(float width, float height) : width(width), height(height) {}
};

struct gl_framebuffer : public gl_framebuffer_object
{
    float width{ 0 }, height{ 0 }, depth{ 0 };
    gl_framebuffer() {}
    gl_framebuffer(float width, float height) : width(width), height(height) {}
    gl_framebuffer(float width, float height, float depth) : width(width), height(height), depth(depth) {}
    void check_complete() { if (glCheckNamedFramebufferStatus(*this, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) throw std::runtime_error("fbo incomplete"); }
};

///////////////////////
//   texture types   //
///////////////////////

struct gl_texture_2d : public gl_texture_2d_object
{
    float width{ 0 }, height{ 0 };
    GLenum storage_format{ 0 };     // sized format of the immutable storage (0 = none yet)
    GLsizei storage_levels{ 0 };
    gl_texture_2d() = default;
    gl_texture_2d(GLuint id) : gl_texture_2d_object(id) { }
    gl_texture_2d(float width, float height) : width(width), height(height) {}

    // Immutable storage only; sets no texture parameters (a new name has the GL defaults). Storage cannot be respecified:
    // the same size, format and level count keep it (a per-frame re-upload), anything else replaces the GL object, so a
    // new name must be re-attached to its framebuffers.
    void allocate(GLsizei width, GLsizei height, GLenum sized_format, GLsizei levels)
    {
        const bool same_storage = storage_format == sized_format && storage_levels == levels &&
                                  this->width == static_cast<float>(width) && this->height == static_cast<float>(height);
        if (same_storage) return;
        if (storage_format != 0) static_cast<gl_texture_2d_object &>(*this) = gl_texture_2d_object();
        glTextureStorage2D(*this, levels, sized_format, width, height);
        storage_format = sized_format;
        storage_levels = levels;
        this->width = static_cast<float>(width);
        this->height = static_cast<float>(height);
    }

    void setup(GLsizei width, GLsizei height, GLenum internal_fmt, GLenum format, GLenum type, const GLvoid * pixels, bool createMipmap = false)
    {
        // Convert unsized internal formats to sized formats for glTextureStorage2D
        GLenum sized_fmt = internal_fmt;
        if (internal_fmt == GL_RGBA) sized_fmt = (type == GL_FLOAT) ? GL_RGBA32F : GL_RGBA8;
        else if (internal_fmt == GL_RGB) sized_fmt = (type == GL_FLOAT) ? GL_RGB32F : GL_RGB8;
        else if (internal_fmt == GL_RG) sized_fmt = (type == GL_FLOAT) ? GL_RG32F : GL_RG8;
        else if (internal_fmt == GL_RED) sized_fmt = (type == GL_FLOAT) ? GL_R32F : GL_R8;
        else if (internal_fmt == GL_DEPTH_COMPONENT) sized_fmt = GL_DEPTH_COMPONENT32F;

        GLsizei levels = createMipmap ? static_cast<GLsizei>(std::floor(std::log2(std::max(width, height)))) + 1 : 1;

        allocate(width, height, sized_fmt, levels);
        if (pixels) glTextureSubImage2D(*this, 0, 0, 0, width, height, format, type, pixels);
        glTextureParameteri(*this, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTextureParameteri(*this, GL_TEXTURE_MIN_FILTER, createMipmap ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
        glTextureParameteri(*this, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTextureParameteri(*this, GL_TEXTURE_WRAP_T, GL_REPEAT);
        if (createMipmap) glGenerateTextureMipmap(*this);
    }
};

struct gl_texture_cube : public gl_texture_cube_object
{
    float width{ 0 }, height{ 0 };
    gl_texture_cube() = default;
    gl_texture_cube(GLuint id) : gl_texture_cube_object(id) { }

    void setup(GLsizei width, GLsizei height, GLenum internal_fmt, GLsizei levels = 1)
    {
        glTextureStorage2D(*this, levels, internal_fmt, width, height);
        glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
        glTextureParameteri(*this, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTextureParameteri(*this, GL_TEXTURE_MIN_FILTER, levels > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
        glTextureParameteri(*this, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTextureParameteri(*this, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTextureParameteri(*this, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
        glTextureParameteri(*this, GL_TEXTURE_BASE_LEVEL, 0);
        glTextureParameteri(*this, GL_TEXTURE_MAX_LEVEL, levels - 1);
        this->width = static_cast<float>(width);
        this->height = static_cast<float>(height);
    }

    void upload_face(GLenum face, GLint level, GLsizei width, GLsizei height, GLenum format, GLenum type, const void* data)
    {
        // face should be 0-5 for +X, -X, +Y, -Y, +Z, -Z
        glTextureSubImage3D(*this, level, 0, 0, face, width, height, 1, format, type, data);
    }
};

// 3D texture or 2D texture array - target is specified in setup()
struct gl_texture_3d
{
    GLuint handle{ 0 };
    float width{ 0 }, height{ 0 }, depth{ 0 };
    gl_texture_3d() = default;
    gl_texture_3d(GLuint id) : handle(id) { }
    gl_texture_3d(float width, float height, float depth) : width(width), height(height), depth(depth) {}
    ~gl_texture_3d() { if (handle) { glDeleteTextures(1, &handle); handle = 0; } }
    gl_texture_3d(const gl_texture_3d &) = delete;
    gl_texture_3d & operator=(const gl_texture_3d &) = delete;
    gl_texture_3d(gl_texture_3d && r) { handle = r.handle; r.handle = 0; width = r.width; height = r.height; depth = r.depth; }
    gl_texture_3d & operator=(gl_texture_3d && r) { if (this != &r) { if (handle) glDeleteTextures(1, &handle); handle = r.handle; r.handle = 0; width = r.width; height = r.height; depth = r.depth; } return *this; }
    operator GLuint() const { return handle; }
    GLuint id() const { return handle; }

    void setup(GLenum target, GLsizei width, GLsizei height, GLsizei depth, GLenum internal_fmt, GLenum format, GLenum type, const GLvoid * pixels)
    {
        // Create texture with the specified target
        if (handle) { glDeleteTextures(1, &handle); handle = 0; }
        glCreateTextures(target, 1, &handle);

        // Convert unsized internal formats to sized formats
        GLenum sized_fmt = internal_fmt;
        if (internal_fmt == GL_DEPTH_COMPONENT) sized_fmt = GL_DEPTH_COMPONENT32F;

        glTextureStorage3D(handle, 1, sized_fmt, width, height, depth);
        if (pixels) glTextureSubImage3D(handle, 0, 0, 0, 0, width, height, depth, format, type, pixels);
        glTextureParameteri(handle, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTextureParameteri(handle, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTextureParameteri(handle, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTextureParameteri(handle, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glTextureParameteri(handle, GL_TEXTURE_WRAP_R, GL_REPEAT);
        this->width = static_cast<float>(width);
        this->height = static_cast<float>(height);
        this->depth = static_cast<float>(depth);
    }
};

// A 2D array texture over a raw name. No GL object exists until allocate(); handle != 0 <=> the fields describe its storage.
struct gl_texture_2d_array
{
    GLuint handle{ 0 };
    GLsizei width{ 0 }, height{ 0 }, layers{ 0 }, levels{ 0 };
    GLenum storage_format{ 0 };
    gl_texture_2d_array() = default;
    ~gl_texture_2d_array() { if (handle) { glDeleteTextures(1, &handle); handle = 0; } }
    gl_texture_2d_array(const gl_texture_2d_array &) = delete;
    gl_texture_2d_array & operator=(const gl_texture_2d_array &) = delete;
    gl_texture_2d_array(gl_texture_2d_array && r) : handle(r.handle), width(r.width), height(r.height), layers(r.layers), levels(r.levels), storage_format(r.storage_format) { r.handle = 0; }
    gl_texture_2d_array & operator=(gl_texture_2d_array && r)
    {
        if (this != &r)
        {
            if (handle) glDeleteTextures(1, &handle);
            handle = r.handle; width = r.width; height = r.height; layers = r.layers; levels = r.levels; storage_format = r.storage_format;
            r.handle = 0;
        }
        return *this;
    }
    operator GLuint() const { return handle; }

    // Immutable storage only, no texture parameters. The same arguments keep the storage; anything else deletes the
    // name and creates a new one, which must be re-attached to its framebuffers.
    void allocate(GLsizei width, GLsizei height, GLsizei layers, GLenum sized_format, GLsizei levels)
    {
        const bool same_storage = handle != 0 && storage_format == sized_format && this->levels == levels &&
                                  this->width == width && this->height == height && this->layers == layers;
        if (same_storage) return;
        if (handle) glDeleteTextures(1, &handle);
        glCreateTextures(GL_TEXTURE_2D_ARRAY, 1, &handle);
        glTextureStorage3D(handle, levels, sized_format, width, height, layers);
        this->width = width;
        this->height = height;
        this->layers = layers;
        this->levels = levels;
        storage_format = sized_format;
    }
};

struct gl_sampler : public gl_sampler_object
{
    // wrap applies to S, T and R
    void setup(GLenum min_filter, GLenum mag_filter, GLenum wrap)
    {
        glSamplerParameteri(*this, GL_TEXTURE_MIN_FILTER, min_filter);
        glSamplerParameteri(*this, GL_TEXTURE_MAG_FILTER, mag_filter);
        glSamplerParameteri(*this, GL_TEXTURE_WRAP_S, wrap);
        glSamplerParameteri(*this, GL_TEXTURE_WRAP_T, wrap);
        glSamplerParameteri(*this, GL_TEXTURE_WRAP_R, wrap);
    }

    void set_border_color(const linalg::aliases::float4 & color) { glSamplerParameterfv(*this, GL_TEXTURE_BORDER_COLOR, color.data()); }

    void set_compare(GLenum func)
    {
        glSamplerParameteri(*this, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
        glSamplerParameteri(*this, GL_TEXTURE_COMPARE_FUNC, func);
    }
};

///////////////////
//   gl_shader   //
///////////////////

class gl_shader
{
    GLuint program{ 0 };
    bool enabled{ false };

protected:

    gl_shader(const gl_shader & r) = delete;
    gl_shader & operator = (const gl_shader & r) = delete;

public:

    gl_shader() = default;

    gl_shader(const GLuint type, const std::string & src)
    {
        program = glCreateProgram();
        try   // a throwing constructor runs no destructor: release the program here
        {

            ::compile_shader(program, type, src.c_str());
            glProgramParameteri(program, GL_PROGRAM_SEPARABLE, GL_TRUE);

            glLinkProgram(program);

            GLint status, length;
            glGetProgramiv(program, GL_LINK_STATUS, &status);

            if (status == GL_FALSE)
            {
                glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
                std::vector<GLchar> buffer(length);
                glGetProgramInfoLog(program, (GLsizei)buffer.size(), nullptr, buffer.data());
                std::cerr << "GL Link Error: " << buffer.data() << std::endl;
                throw std::runtime_error("GLSL Link Failure");
            }
        }
        catch (...)
        {
            glDeleteProgram(program);
            program = 0;
            throw;
        }
    }

    gl_shader(const std::string & vert, const std::string & frag, const std::string & geom = "")
    {
        program = glCreateProgram();
        try   // a throwing constructor runs no destructor: release the program here
        {

            glProgramParameteri(program, GL_PROGRAM_SEPARABLE, GL_FALSE);

            ::compile_shader(program, GL_VERTEX_SHADER, vert.c_str());
            ::compile_shader(program, GL_FRAGMENT_SHADER, frag.c_str());

            if (geom.length() != 0) ::compile_shader(program, GL_GEOMETRY_SHADER, geom.c_str());

            glLinkProgram(program);

            GLint status, length;
            glGetProgramiv(program, GL_LINK_STATUS, &status);

            if (status == GL_FALSE)
            {
                glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
                std::vector<GLchar> buffer(length);
                glGetProgramInfoLog(program, (GLsizei)buffer.size(), nullptr, buffer.data());
                std::cerr << "GL Link Error: " << buffer.data() << std::endl;
                throw std::runtime_error("GLSL Link Failure");
            }
        }
        catch (...)
        {
            glDeleteProgram(program);
            program = 0;
            throw;
        }
    }

    ~gl_shader() { if (program) glDeleteProgram(program); }

    gl_shader(gl_shader && r) : gl_shader()
    { 
        *this = std::move(r); 
    }

    gl_shader & operator = (gl_shader && r)
    {
        std::swap(program, r.program);
        std::swap(enabled, r.enabled);
        return *this;
    }

    GLuint handle() const { return program; }
    GLint get_uniform_location(const std::string & name) const { return glGetUniformLocation(program, name.c_str()); }

    std::map<uint32_t, std::string> reflect()
    {
        std::map<uint32_t, std::string> locations;
        GLint count;
        glGetProgramiv(program, GL_ACTIVE_UNIFORMS, &count);
        for (GLuint i = 0; i < static_cast<GLuint>(count); ++i)
        {
            char buffer[1024]; GLenum type; GLsizei length; GLint size, block_index;
            glGetActiveUniform(program, i, sizeof(buffer), &length, &size, &type, buffer);
            glGetActiveUniformsiv(program, 1, &i, GL_UNIFORM_BLOCK_INDEX, &block_index);
            if (block_index != -1) continue;
            GLint loc = glGetUniformLocation(program, buffer);
            locations[loc] = std::string(buffer);
        }
        return locations;
    }

    void uniform(const std::string & name, int scalar) const { glProgramUniform1i(program, get_uniform_location(name), scalar); }
    void uniform(const std::string & name, float scalar) const { glProgramUniform1f(program, get_uniform_location(name), scalar); }
    void uniform(const std::string & name, const linalg::aliases::float2 & vec) const { glProgramUniform2fv(program, get_uniform_location(name), 1, vec.data() ); }
    void uniform(const std::string & name, const linalg::aliases::float3 & vec) const { glProgramUniform3fv(program, get_uniform_location(name), 1, vec.data() ); }
    void uniform(const std::string & name, const linalg::aliases::float4 & vec) const { glProgramUniform4fv(program, get_uniform_location(name), 1, vec.data() ); }
    void uniform(const std::string & name, const linalg::aliases::float3x3 & mat) const { glProgramUniformMatrix3fv(program, get_uniform_location(name), 1, GL_FALSE, mat.data()); }
    void uniform(const std::string & name, const linalg::aliases::float4x4 & mat) const { glProgramUniformMatrix4fv(program, get_uniform_location(name), 1, GL_FALSE, mat.data()); }

    void uniform(const std::string & name, const int elements, const std::vector<int> & scalar) const { glProgramUniform1iv(program, get_uniform_location(name), elements, scalar.data()); }
    void uniform(const std::string & name, const int elements, const std::vector<float> & scalar) const { glProgramUniform1fv(program, get_uniform_location(name), elements, scalar.data()); }
    void uniform(const std::string & name, const int elements, const std::vector<linalg::aliases::float2> & vec) const { glProgramUniform2fv(program, get_uniform_location(name), elements, vec[0].data()); }
    void uniform(const std::string & name, const int elements, const std::vector<linalg::aliases::float3> & vec) const { glProgramUniform3fv(program, get_uniform_location(name), elements, vec[0].data()); }
    void uniform(const std::string & name, const int elements, const std::vector<linalg::aliases::float3x3> & mat) const { glProgramUniformMatrix3fv(program, get_uniform_location(name), elements, GL_FALSE, mat[0].data()); }
    void uniform(const std::string & name, const int elements, const std::vector<linalg::aliases::float4x4> & mat) const { glProgramUniformMatrix4fv(program, get_uniform_location(name), elements, GL_FALSE, mat[0].data()); }

    void texture(GLint loc, GLenum target, int unit, GLuint tex) const
    {
        (void)target; // Target is no longer needed with core DSA
        glBindTextureUnit(unit, tex);
        glProgramUniform1i(program, loc, unit);
    }

    void texture(const char * name, int unit, GLuint tex, GLenum target) const { texture(get_uniform_location(name), target, unit, tex); }

    void bind() { if (program > 0) enabled = true; glUseProgram(program); }
    void unbind() { enabled = false; glUseProgram(0); }
};


class gl_shader_compute
{
    GLuint program{ 0 };

protected:

    gl_shader_compute(const gl_shader_compute & r) = delete;
    gl_shader_compute & operator = (const gl_shader_compute & r) = delete;

public:

    gl_shader_compute() = default;

    gl_shader_compute(const std::string & compute)
    {
        program = glCreateProgram();
        try   // a throwing constructor runs no destructor: release the program here
        {

            glProgramParameteri(program, GL_PROGRAM_SEPARABLE, GL_FALSE);

            ::compile_shader(program, GL_COMPUTE_SHADER, compute.c_str());

            glLinkProgram(program);

            GLint status, length;
            glGetProgramiv(program, GL_LINK_STATUS, &status);

            if (status == GL_FALSE)
            {
                glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
                std::vector<GLchar> buffer(length);
                glGetProgramInfoLog(program, (GLsizei)buffer.size(), nullptr, buffer.data());
                std::cerr << "GL Link Error: " << buffer.data() << std::endl;
                throw std::runtime_error("GLSL Link Failure");
            }
        }
        catch (...)
        {
            glDeleteProgram(program);
            program = 0;
            throw;
        }
    }

    std::map<uint32_t, std::string> reflect()
    {
        std::map<uint32_t, std::string> locations;
        GLint count;
        glGetProgramiv(program, GL_ACTIVE_UNIFORMS, &count);
        for (GLuint i = 0; i < static_cast<GLuint>(count); ++i)
        {
            char buffer[1024]; GLenum type; GLsizei length; GLint size, block_index;
            glGetActiveUniform(program, i, sizeof(buffer), &length, &size, &type, buffer);
            glGetActiveUniformsiv(program, 1, &i, GL_UNIFORM_BLOCK_INDEX, &block_index);
            if (block_index != -1) continue;
            GLint loc = glGetUniformLocation(program, buffer);
            locations[loc] = std::string(buffer);
        }
        return locations;
    }

    ~gl_shader_compute() { if (program) glDeleteProgram(program); }

    gl_shader_compute(gl_shader_compute && r) : gl_shader_compute()
    {
        *this = std::move(r);
    }

    gl_shader_compute & operator = (gl_shader_compute && r)
    {
        std::swap(program, r.program);
        return *this;
    }

    GLuint handle() const { return program; }
    GLint get_uniform_location(const std::string & name) const { return glGetUniformLocation(program, name.c_str()); }

    void dispatch(const GLuint numGroupsX, const GLuint numGroupsY, const GLuint numGroupsZ) const
    {
        glUseProgram(program);
        glDispatchCompute(numGroupsX, numGroupsY, numGroupsZ);
    }

    void dispatch(const linalg::aliases::uint3 & numGroups) const
    {
        dispatch(numGroups.x, numGroups.y, numGroups.z);
    }

    linalg::aliases::uint3 get_max_workgroup_size() const
    {
        int maxSize;
        linalg::aliases::uint3 ret;
        glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_SIZE, 0, &maxSize); ret.x = maxSize;
        glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_SIZE, 1, &maxSize); ret.y = maxSize;
        glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_SIZE, 2, &maxSize); ret.z = maxSize;
        return ret;
    }

    int get_max_threads_per_workgroup()
    {
        int maxInvocations;
        glGetIntegerv(GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS, &maxInvocations);
        return maxInvocations;
    }

    void uniform(const std::string & name, int scalar) const { glProgramUniform1i(program, get_uniform_location(name), scalar); }
    void uniform(const std::string & name, float scalar) const {  glProgramUniform1f(program, get_uniform_location(name), scalar); }
    void uniform(const std::string & name, const linalg::aliases::float2 & vec) const { glProgramUniform2fv(program, get_uniform_location(name), 1, &vec.x); }
    void uniform(const std::string & name, const linalg::aliases::float4 & vec) const { glProgramUniform4fv(program, get_uniform_location(name), 1, &vec.x); }
    void uniform(const std::string & name, const int elements, const std::vector<linalg::aliases::float4> & vec) const { glProgramUniform4fv(program, get_uniform_location(name), elements, &vec[0].x); }
    void uniform(const std::string & name, const linalg::aliases::float3 & vec) const { glProgramUniform3fv(program, get_uniform_location(name), 1, vec.data()); }
    void uniform(const std::string & name, const linalg::aliases::int2 & vec) const { glProgramUniform2iv(program, get_uniform_location(name), 1, vec.data()); }
    void uniform(const std::string & name, const linalg::aliases::float4x4 & mat) const { glProgramUniformMatrix4fv(program, get_uniform_location(name), 1, GL_FALSE, mat.data()); }

    void texture(GLint loc, GLenum target, int unit, GLuint tex) const
    {
        (void)target; // Target is no longer needed with core DSA
        glUseProgram(program);
        glBindTextureUnit(unit, tex);
        glProgramUniform1i(program, loc, unit);
    }

    void texture(const char * name, int unit, GLuint tex, GLenum target) const
    {
        texture(get_uniform_location(name), target, unit, tex);
    }

    void bind() const { glUseProgram(program); }
    void unbind() const { glUseProgram(0); }

    void bind_buffer(GLenum target, GLuint binding, GLuint buffer) const
    {
        glBindBufferBase(target, binding, buffer);
    }

    void bind_ssbo(GLuint binding, GLuint buffer) const
    {
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, binding, buffer);
    }

    void bind_ubo(GLuint binding, GLuint buffer) const
    {
        glBindBufferBase(GL_UNIFORM_BUFFER, binding, buffer);
    }

    void bind_image(GLuint unit, GLuint texture, GLenum access, GLenum format, GLint level = 0, GLboolean layered = GL_FALSE, GLint layer = 0) const
    {
        glBindImageTexture(unit, texture, level, layered, layer, access, format);
    }

    void dispatch_and_barrier(GLuint num_groups_x, GLuint num_groups_y, GLuint num_groups_z, GLbitfield barrier_bits) const
    {
        glUseProgram(program);
        glDispatchCompute(num_groups_x, num_groups_y, num_groups_z);
        glMemoryBarrier(barrier_bits);
    }

    void dispatch_and_barrier(const linalg::aliases::uint3 & num_groups, GLbitfield barrier_bits) const
    {
        dispatch_and_barrier(num_groups.x, num_groups.y, num_groups.z, barrier_bits);
    }
};

/////////////////
//   gl_mesh   //
////////////////

class gl_mesh
{
    gl_vertex_array_object vao;

    gl_buffer vertexBuffer;
    gl_buffer instanceBuffer;
    gl_buffer indexBuffer;

    // Invariant: indexType != 0 <=> indexBuffer is attached to vao as its element buffer (set_index_data attaches, set_non_indexed detaches).
    GLenum drawMode = GL_TRIANGLES;
    GLenum indexType = 0;
    GLsizei indexCount = 0;
    // DEAD CODE (cleanup required): instanceStride is written in set_instance_attribute and never read.
    GLsizei vertexStride = 0, instanceStride = 0;

public:
     
    gl_mesh() = default;
    ~gl_mesh() = default;
    gl_mesh(gl_mesh && r) { *this = std::move(r); }
    gl_mesh(const gl_mesh & r) = delete;
    gl_mesh & operator = (gl_mesh && r) = default;
    gl_mesh & operator = (const gl_mesh & r) = delete;

    void set_non_indexed(GLenum newMode)
    {
        drawMode = newMode;
        indexType = 0;
        indexCount = 0;
        glVertexArrayElementBuffer(vao, 0);
        indexBuffer = gl_buffer();
    }

    bool has_data() const { return vertexBuffer.size > 0; }
    GLenum get_draw_mode() const { return drawMode; }

    void draw_elements(int instances = 0)
    {
        if (vertexBuffer.size)
        {
            glBindVertexArray(vao);

            if (indexType)
            {
                if (instances) glDrawElementsInstanced(drawMode, indexCount, indexType, nullptr, instances);
                else glDrawElements(drawMode, indexCount, indexType, nullptr);
            }
            else
            {
                if (instances) glDrawArraysInstanced(drawMode, 0, static_cast<GLsizei>(vertexBuffer.size / vertexStride), instances);
                else glDrawArrays(drawMode, 0, static_cast<GLsizei>(vertexBuffer.size / vertexStride));
            }
            glBindVertexArray(0);

            gl_check_error(__FILE__, __LINE__);
        }
    }

    void set_vertex_data(GLsizeiptr size, const GLvoid * data, GLenum usage) { vertexBuffer.set_buffer_data(size, data, usage); }
    gl_buffer & get_vertex_data_buffer() { return vertexBuffer; };

    void set_instance_data(GLsizeiptr size, const GLvoid * data, GLenum usage) { instanceBuffer.set_buffer_data(size, data, usage); }

    void set_index_data(GLenum mode, GLenum type, GLsizei count, const GLvoid * data, GLenum usage)
    {
        drawMode = mode;
        indexType = type;
        indexCount = count;
        indexBuffer.set_buffer_data(gl_size_bytes(type) * count, data, usage);
        glVertexArrayElementBuffer(vao, indexBuffer);
    }

    gl_buffer & get_index_data_buffer() { return indexBuffer; };

    // Binding index = attribute index: each attribute carries its own buffer, offset and stride (the core form of the EXT-DSA call).
    // A core stride of 0 repeats one element for every vertex rather than meaning "tightly packed", so stride must be explicit.
    void set_attribute(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const GLvoid * offset)
    {
        assert(stride > 0);
        glVertexArrayVertexBuffer(vao, index, vertexBuffer, (GLintptr)offset, stride);
        glVertexArrayAttribFormat(vao, index, size, type, normalized, 0);
        glVertexArrayAttribBinding(vao, index, index);
        glEnableVertexArrayAttrib(vao, index);
        vertexStride = stride;
    }

    void set_instance_attribute(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const GLvoid * offset)
    {
        assert(stride > 0);
        glVertexArrayVertexBuffer(vao, index, instanceBuffer, (GLintptr)offset, stride);
        glVertexArrayAttribFormat(vao, index, size, type, normalized, 0);
        glVertexArrayAttribBinding(vao, index, index);
        glVertexArrayBindingDivisor(vao, index, 1);
        glEnableVertexArrayAttrib(vao, index);
        instanceStride = stride;
    }

    void disable_attribute(GLuint index) { glDisableVertexArrayAttrib(vao, index); }

    void set_indices(GLenum mode, GLsizei count, const uint8_t * indices, GLenum usage) { set_index_data(mode, GL_UNSIGNED_BYTE, count, indices, usage); }
    void set_indices(GLenum mode, GLsizei count, const uint16_t * indices, GLenum usage) { set_index_data(mode, GL_UNSIGNED_SHORT, count, indices, usage); }
    void set_indices(GLenum mode, GLsizei count, const uint32_t * indices, GLenum usage) { set_index_data(mode, GL_UNSIGNED_INT, count, indices, usage); }

    template<class T> void set_vertices(size_t count, const T * vertices, GLenum usage) { set_vertex_data(count * sizeof(T), vertices, usage); }
    template<class T> void set_vertices(const std::vector<T> & vertices, GLenum usage) { set_vertices(vertices.size(), vertices.data(), usage); }
    template<class T, int N> void set_vertices(const T(&vertices)[N], GLenum usage) { set_vertices(N, vertices, usage); }

    template<class V>void set_attribute(GLuint index, float V::*field) { set_attribute(index, 1, GL_FLOAT, GL_FALSE, sizeof(V), &(((V*)0)->*field)); }
    template<class V, int N> void set_attribute(GLuint index, linalg::vec<float, N> V::*field) { set_attribute(index, N, GL_FLOAT, GL_FALSE, sizeof(V), &(((V*)0)->*field)); }

    template<class T> void set_elements(GLsizei count, const linalg::vec<T, 2> * elements, GLenum usage) { set_indices(GL_LINES, count * 2, &elements->x, usage); }
    template<class T> void set_elements(GLsizei count, const linalg::vec<T, 3> * elements, GLenum usage) { set_indices(GL_TRIANGLES, count * 3, &elements->x, usage); }
    template<class T> void set_elements(const std::vector<T> & elements, GLenum usage) { set_elements((GLsizei)elements.size(), elements.data(), usage); }

    template<class T, int N> void set_elements(const T(&elements)[N], GLenum usage) { set_elements(N, elements, usage); }
};

#endif // end polymer_gl_api_hpp