#ifndef gl_mesh_util_hpp
#define gl_mesh_util_hpp

#include "polymer-core/math/math-core.hpp"
#include "polymer-core/util/string-utils.hpp"
#include "polymer-core/util/file-io.hpp"
#include "polymer-core/tools/geometry.hpp"

#include "polymer-gfx-gl/gl-api.hpp"
#include "polymer-gfx-gl/gl-loaders.hpp"

#include <sstream>
#include <vector>
#include <fstream>
#include <algorithm>
#include <assert.h>

#if defined(POLYMER_PLATFORM_WINDOWS)
#pragma warning(push)
#pragma warning(disable : 4244)
#pragma warning(disable : 4267)
#endif

namespace polymer
{
    // Interleaved upload into the mesh's existing buffers. Locations: 0 position, 1 normal, 2 color (vec4), 3 uv0, 4 tangent, 5 bitangent.
    // Streams absent from the geometry are disabled, so a layout change between updates never reads a stale stream.
    // Empty faces leave the index state untouched (a caller's set_non_indexed mode survives updates).
    inline void update_mesh_from_geometry(gl_mesh & mesh, const geometry & geometry, const GLenum usage)
    {
        int vertexOffset = 0;
        int normalOffset = 0;
        int colorOffset = 0;
        int texOffset = 0;
        int tanOffset = 0;
        int bitanOffset = 0;

        int components = 3;

        if (geometry.normals.size() != 0)
        {
            normalOffset = components; components += 3;
        }

        if (geometry.colors.size() != 0)
        {
            colorOffset = components; components += 4;
        }

        if (geometry.texcoord0.size() != 0)
        {
            texOffset = components; components += 2;
        }

        if (geometry.tangents.size() != 0)
        {
            tanOffset = components; components += 3;
        }

        if (geometry.bitangents.size() != 0)
        {
            bitanOffset = components; components += 3;
        }

        std::vector<float> buffer;
        buffer.reserve(geometry.vertices.size() * components);

        for (size_t i = 0; i < geometry.vertices.size(); ++i)
        {
            buffer.push_back(geometry.vertices[i].x);
            buffer.push_back(geometry.vertices[i].y);
            buffer.push_back(geometry.vertices[i].z);

            if (normalOffset)
            {
                buffer.push_back(geometry.normals[i].x);
                buffer.push_back(geometry.normals[i].y);
                buffer.push_back(geometry.normals[i].z);
            }

            if (colorOffset)
            {
                buffer.push_back(geometry.colors[i].x);
                buffer.push_back(geometry.colors[i].y);
                buffer.push_back(geometry.colors[i].z);
                buffer.push_back(geometry.colors[i].w);
            }

            if (texOffset)
            {
                buffer.push_back(geometry.texcoord0[i].x);
                buffer.push_back(geometry.texcoord0[i].y);
            }

            if (tanOffset)
            {
                buffer.push_back(geometry.tangents[i].x);
                buffer.push_back(geometry.tangents[i].y);
                buffer.push_back(geometry.tangents[i].z);
            }

            if (bitanOffset)
            {
                buffer.push_back(geometry.bitangents[i].x);
                buffer.push_back(geometry.bitangents[i].y);
                buffer.push_back(geometry.bitangents[i].z);
            }
        }

        mesh.set_vertex_data(buffer.size() * sizeof(float), buffer.data(), usage);
        mesh.set_attribute(0, 3, GL_FLOAT, GL_FALSE, components * sizeof(float), ((float*)0) + vertexOffset);
        if (normalOffset) mesh.set_attribute(1, 3, GL_FLOAT, GL_FALSE, components * sizeof(float), ((float*)0) + normalOffset); else mesh.disable_attribute(1);
        if (colorOffset) mesh.set_attribute(2, 4, GL_FLOAT, GL_FALSE, components * sizeof(float), ((float*)0) + colorOffset); else mesh.disable_attribute(2);
        if (texOffset) mesh.set_attribute(3, 2, GL_FLOAT, GL_FALSE, components * sizeof(float), ((float*)0) + texOffset); else mesh.disable_attribute(3);
        if (tanOffset) mesh.set_attribute(4, 3, GL_FLOAT, GL_FALSE, components * sizeof(float), ((float*)0) + tanOffset); else mesh.disable_attribute(4);
        if (bitanOffset) mesh.set_attribute(5, 3, GL_FLOAT, GL_FALSE, components * sizeof(float), ((float*)0) + bitanOffset); else mesh.disable_attribute(5);

        if (geometry.faces.size() > 0)
        {
            mesh.set_elements(geometry.faces, usage);
        }
    }

    inline gl_mesh make_mesh_from_geometry(const geometry & geometry, const GLenum usage = GL_STATIC_DRAW)
    {
        assert(geometry.vertices.size() > 0);

        gl_mesh m;
        update_mesh_from_geometry(m, geometry, usage);
        return m;
    }

}

#pragma warning(pop)

#endif // gl_mesh_util_hpp
