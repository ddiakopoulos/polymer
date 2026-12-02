#pragma once

#ifndef polymer_shadow_cascades_hpp
#define polymer_shadow_cascades_hpp

#include "polymer-core/math/math-core.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

namespace polymer
{
    // The layers of the shadow array, one entry each: the cascades of fit_shadow_cascades or the one layer of fit_shadow_bounds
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

    // One orthographic layer that holds a world-space box seen along light_dir (towards the light), for any view: the
    // window is the box's light-space extent plus 2% on each side, and the depth range reaches 2% of the box diagonal past
    // the box on each side, so no corner sits on a clip plane. The box must hold every caster and every receiver: a
    // receiver outside its depth range reads the border or a wrong depth. Its split spans every view depth, so receivers
    // never leave the layer. The box needs min <= max (pbr_renderer::render checks it) and a non-zero extent across
    // light_dir on both window axes: a flat box seen edge-on or a segment along the light has a zero-width window, whose
    // projection divides by zero, so it throws.
    inline shadow_cascades fit_shadow_bounds(const aabb_3d & bounds, const float3 & light_dir)
    {
        const float3 l = normalize(light_dir);
        const float3 forward = -l;
        const float3 up_hint = std::abs(forward.z) > 0.95f ? float3(0.f, 1.f, 0.f) : float3(0.f, 0.f, 1.f);
        const float3 side = normalize(cross(forward, up_hint));
        const float3 up = cross(side, forward);
        const float diagonal = length(bounds.size());
        const float3 eye = bounds.center() + l * diagonal;
        const float4x4 view = {{side.x, up.x, -forward.x, 0.f}, {side.y, up.y, -forward.y, 0.f}, {side.z, up.z, -forward.z, 0.f},
                               {-dot(side, eye), -dot(up, eye), dot(forward, eye), 1.f}};

        float2 xy_min(std::numeric_limits<float>::max(), std::numeric_limits<float>::max());
        float2 xy_max(-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max());
        float z_min = std::numeric_limits<float>::max();
        float z_max = -std::numeric_limits<float>::max();
        for (int k = 0; k < 8; ++k)
        {
            const float3 corner((k & 1) ? bounds.max().x : bounds.min().x, (k & 2) ? bounds.max().y : bounds.min().y, (k & 4) ? bounds.max().z : bounds.min().z);
            const float4 v = view * float4(corner, 1.f);
            xy_min = min(xy_min, float2(v.x, v.y));
            xy_max = max(xy_max, float2(v.x, v.y));
            z_min = std::min(z_min, static_cast<float>(v.z));
            z_max = std::max(z_max, static_cast<float>(v.z));
        }
        if (!(minelem(xy_max - xy_min) > 0.f)) throw std::invalid_argument("fit_shadow_bounds: the box has no extent across the light direction (a flat box seen edge-on or a segment along the light)");
        const float2 pad = (xy_max - xy_min) * 0.02f;
        const float depth_pad = diagonal * 0.02f;
        xy_min -= pad;
        xy_max += pad;
        const float4x4 projection = make_orthographic_matrix(xy_min.x, xy_max.x, xy_min.y, xy_max.y, -z_max - depth_pad, -z_min + depth_pad);

        shadow_cascades out;
        out.view_matrices.push_back(view);
        out.proj_matrices.push_back(projection);
        out.shadow_matrices.push_back(projection * view);
        out.split_planes.push_back(float2(-std::numeric_limits<float>::max(), std::numeric_limits<float>::max()));
        return out;
    }
}

#endif // end polymer_shadow_cascades_hpp
