#pragma once

#ifndef gl_loaders_hpp
#define gl_loaders_hpp

#include "polymer-gfx-gl/gl-api.hpp"

#include "polymer-core/util/file-io.hpp"
#include "polymer-core/tools/image-buffer.hpp"

#include "stb/stb_image.h" 
#include "gli/gli.hpp"

namespace polymer
{

    inline void flip_image_inplace(unsigned char * pixels, const uint32_t width, const uint32_t height, const uint32_t bytes_per_pixel)
    {
        const size_t stride = width * bytes_per_pixel;
        std::vector<unsigned char> row(stride);
        unsigned char * low = pixels;
        unsigned char * high = &pixels[(height - 1) * stride];

        for (; low < high; low += stride, high -= stride)
        {
            std::memcpy(row.data(), low, stride);
            std::memcpy(low, high, stride);
            std::memcpy(high, row.data(), stride);
        }
    }

    inline std::vector<uint8_t> load_image_data(const std::string & path, int32_t * out_width = nullptr, int32_t * out_height = nullptr, int32_t * out_bpp = nullptr, bool flip = false)
    {
        auto binaryFile = read_file_binary(path);

        if (flip) stbi_set_flip_vertically_on_load(1);
        else stbi_set_flip_vertically_on_load(0);

        int width = 0, height = 0, nBytes = 0;
        auto data = stbi_load_from_memory(binaryFile.data(), (int)binaryFile.size(), &width, &height, &nBytes, 0);
        // A failed decode returns null and leaves the sizes unset; report it like a missing file
        if (!data) throw std::runtime_error("could not decode image " + path + ": " + stbi_failure_reason());
        std::vector<uint8_t> d(width * height * nBytes);
        std::memcpy(d.data(), data, nBytes * width * height);
        stbi_image_free(data);

        if (out_bpp) *out_bpp = nBytes;
        if (out_width) *out_width = width;
        if (out_height) *out_height = height;

        return d;
    }

    inline image_buffer<uint8_t> load_image_buffer(const std::string & path, bool flip = false)
    {
        int32_t width {0};
        int32_t height {0};
        int32_t channels {0};
        std::vector<uint8_t> data = load_image_data(path, &width, &height, &channels, flip);

        image_buffer<uint8_t> result(int2(width, height), channels);
        std::memcpy(result.data(), data.data(), result.size_bytes());

        return std::move(result);
    }

    inline bool is_srgb_texture(const std::string & filename)
    {
        std::string lower_name = filename;
        std::transform(lower_name.begin(), lower_name.end(), lower_name.begin(), ::tolower);
        return lower_name.find("basecolor") != std::string::npos ||
               lower_name.find("albedo") != std::string::npos ||
               lower_name.find("diffuse") != std::string::npos ||
               lower_name.find("emissive") != std::string::npos;
    }

    // Mipmapped texture from an image file. Rows upload tightly packed (GL_UNPACK_ALIGNMENT 1, restored afterwards).
    // srgb applies to 3- and 4-channel images; 1- and 2-channel images are linear R8 / RG8.
    inline gl_texture_2d load_image_texture(const std::string & path, const bool flip, const bool srgb)
    {
        int32_t width = 0, height = 0, channels = 0;
        const std::vector<uint8_t> pixels = load_image_data(path, &width, &height, &channels, flip);

        GLenum internal_fmt = 0, format = 0;
        switch (channels)
        {
        case 1: internal_fmt = GL_RED; format = GL_RED; break;
        case 2: internal_fmt = GL_RG; format = GL_RG; break;
        case 3: internal_fmt = srgb ? GL_SRGB8 : GL_RGB; format = GL_RGB; break;
        case 4: internal_fmt = srgb ? GL_SRGB8_ALPHA8 : GL_RGBA; format = GL_RGBA; break;
        default: throw std::runtime_error("unsupported number of channels");
        }

        GLint last_alignment = 4;
        glGetIntegerv(GL_UNPACK_ALIGNMENT, &last_alignment);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        gl_texture_2d tex;
        tex.setup(width, height, internal_fmt, format, GL_UNSIGNED_BYTE, pixels.data(), true);
        glPixelStorei(GL_UNPACK_ALIGNMENT, last_alignment);

        glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        return tex;
    }

    inline gl_texture_2d load_image(const std::string & path, bool flip = false) { return load_image_texture(path, flip, false); }
    inline gl_texture_2d load_image_srgb(const std::string & path, bool flip = false) { return load_image_texture(path, flip, true); }

    inline gl_texture_cube load_cubemap(const gli::texture_cube & tex)
    {
        gl_texture_cube t;

        gli::gl GL(gli::gl::PROFILE_GL33);
        gli::gl::format const fmt = GL.translate(tex.format(), tex.swizzles());

        // Get dimensions from the base level
        auto w = GLsizei(tex[0][0].extent().x);
        auto h = GLsizei(tex[0][0].extent().y);
        GLsizei levels = static_cast<GLsizei>(tex.levels());

        // Allocate storage for all faces and mip levels
        t.setup(w, h, fmt.Internal, levels);

        // Upload each face and mip level
        for (gli::texture_cube::size_type face = 0; face < 6; ++face)
        {
            for (std::size_t level = 0; level < tex.levels(); ++level)
            {
                auto level_w = GLsizei(tex[face][level].extent().x);
                auto level_h = GLsizei(tex[face][level].extent().y);
                t.upload_face(static_cast<GLenum>(face), static_cast<GLint>(level), level_w, level_h, fmt.External, fmt.Type, tex[face][level].data());
            }
        }

        gl_check_error(__FILE__, __LINE__);
        return t;
    }

} // end namespace polymer

#endif // gl_loaders_hpp
