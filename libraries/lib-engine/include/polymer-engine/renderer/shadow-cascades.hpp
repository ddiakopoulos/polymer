#pragma once

#ifndef polymer_shadow_cascades_hpp
#define polymer_shadow_cascades_hpp

#include "polymer-core/math/math-core.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace polymer
{
    struct shadow_cascades
    {
        std::vector<float2> split_planes;
        std::vector<float4x4> view_matrices;
        std::vector<float4x4> proj_matrices;
        std::vector<float4x4> shadow_matrices;
    };

    // Stable (texel-snapped, bounding-sphere) cascades for a directional light, splitting the view-space depth range
    // [near_clip, far_clip] of a perspective view (pbr_renderer passes min(shadow distance, the view's far clip) as
    // far_clip). An orthographic projection has no vfov: its cascades come out wrong. The clip parameters are never
    // named near/far: windows.h defines both as macros.
    inline shadow_cascades fit_shadow_cascades(const float4x4 & view, const float near_clip, const float far_clip, const float aspect, const float vfov, const float3 & light_dir, const float resolution, const float split_lambda, const uint32_t cascade_count)
    {
        shadow_cascades out;

        for (size_t C = 0; C < cascade_count; ++C)
        {
            const float splitIdx = static_cast<float>(cascade_count);

            // Find the split planes using GPU Gem 3. Chap 10 "Practical Split Scheme".
            // http://http.developer.nvidia.com/GPUGems3/gpugems3_ch10.html
            const float splitNear = C > 0 ? mix(near_clip + (static_cast<float>(C) / splitIdx) * (far_clip - near_clip),
                near_clip * pow(far_clip / near_clip, static_cast<float>(C) / splitIdx), split_lambda) : near_clip;

            const float splitFar = C < splitIdx - 1 ? mix(near_clip + (static_cast<float>(C + 1) / splitIdx) * (far_clip - near_clip),
                near_clip * pow(far_clip / near_clip, static_cast<float>(C + 1) / splitIdx), split_lambda) : far_clip;

            const float4x4 splitProjectionMatrix = make_projection_matrix(vfov, aspect, splitNear, splitFar);

            // Extract the frustum points
            float4 splitFrustumVerts[8] = {
                { -1.f, -1.f, -1.f, 1.f }, // Near plane
                { -1.f,  1.f, -1.f, 1.f },
                { +1.f,  1.f, -1.f, 1.f },
                { +1.f, -1.f, -1.f, 1.f },
                { -1.f, -1.f,  1.f, 1.f }, // Far plane
                { -1.f,  1.f,  1.f, 1.f },
                { +1.f,  1.f,  1.f, 1.f },
                { +1.f, -1.f,  1.f, 1.f }
            };

            for (unsigned int j = 0; j < 8; ++j)
            {
                splitFrustumVerts[j] = float4(transform_coord(inverse((splitProjectionMatrix * view)), splitFrustumVerts[j].xyz), 1);
            }

            float3 frustumCentroid = float3(0, 0, 0);
            for (size_t i = 0; i < 8; ++i) frustumCentroid += splitFrustumVerts[i].xyz;
            frustumCentroid /= 8.0f;

            // Calculate the radius of a bounding sphere surrounding the frustum corners in worldspace
            // This can be precomputed if the camera frustum does not change
            float sphereRadius = 0.0f;
            for (int i = 0; i < 8; ++i)
            {
                const float dist = length(splitFrustumVerts[i].xyz - frustumCentroid) * 1.0f;
                sphereRadius = std::max(sphereRadius, dist);
            }

            sphereRadius = (std::ceil(sphereRadius * 16.0f) / 16.0f);

            const float3 maxExtents = float3(sphereRadius, sphereRadius, sphereRadius);
            const float3 minExtents = -maxExtents;

            const transform cascadePose = lookat_rh(frustumCentroid + light_dir * -minExtents.z, frustumCentroid);
            const float4x4 splitViewMatrix = cascadePose.view_matrix();

            const float3 cascadeExtents = maxExtents - minExtents;
            float4x4 shadowProjectionMatrix = make_orthographic_matrix(minExtents.x, maxExtents.x, minExtents.y, maxExtents.y, 0.0f, cascadeExtents.z);

            // Create a rounding matrix by projecting the world-space origin and determining the fractional offset in texel space
            float3 shadowOrigin = transform_coord((shadowProjectionMatrix * splitViewMatrix), float3(0, 0, 0));
            shadowOrigin *= (resolution * 0.5f);

            const float4 roundedOrigin = round(float4(shadowOrigin, 1));
            float4 roundOffset = roundedOrigin - float4(shadowOrigin, 1);
            roundOffset *= 2.0f / resolution;
            roundOffset.z = 0;
            roundOffset.w = 0;
            shadowProjectionMatrix[3] += roundOffset;

            const float4x4 theShadowMatrix = (shadowProjectionMatrix * splitViewMatrix);

            out.view_matrices.push_back(splitViewMatrix);
            out.proj_matrices.push_back(shadowProjectionMatrix);
            out.shadow_matrices.push_back(theShadowMatrix);
            out.split_planes.push_back(float2(splitNear, splitFar));
        }

        return out;
    }
}

#endif // end polymer_shadow_cascades_hpp
