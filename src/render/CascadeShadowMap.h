// spt3d/src/render/CascadeShadowMap.h — Cascaded Shadow Maps (Unity URP-equivalent)
// [THREAD: main] — Single-threaded access, no synchronization needed.
//
// Design:
//   Implements 2–4 cascade shadow splits with:
//     - PSSM (Practical Split Scheme): blends logarithmic and linear splits
//     - Sphere-based cascade bounding for stable shadow edges (no swimming)
//     - Texel snapping to eliminate sub-texel jitter on camera movement
//     - 2×2 texture atlas layout (single depth RT, 4 viewports)
//     - Soft cascade blending in fragment shader (via ShaderChunks::kShadowCSM)
//
// Usage:
//   CascadeShadowMap csm;
//   csm.init(config);                                          // once
//   csm.update(mainCamera, lightDir, screenW, screenH);        // each frame
//   // Renderer internally calls csm.cascade(i) for each sub-viewport
//
// Integration with existing Pipeline system:
//   The shadow pass (pass 0) remains a single RenderPass targeting the atlas RT.
//   The Renderer internally loops over cascades during pass-0 flush, setting
//   the viewport and uploading per-cascade lightVP before each sub-draw.
//   This preserves the existing passIndex scheme (0=shadow, 1=forward, 2=overlay).
#pragma once

#include "../Types.h"
#include "../Handle.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>

namespace spt3d {

// =========================================================================
//  Configuration
// =========================================================================

struct CSMConfig {
    int   cascadeCount      = 4;        // 1–4 cascades (1 = single shadow map)
    int   cascadeResolution = 1024;     // per-cascade resolution in pixels
    float maxShadowDistance = 50.0f;    // world-space max shadow range
    float splitLambda       = 0.75f;    // PSSM blend: 0=linear, 1=logarithmic
    float splitBias         = 0.0f;     // extra offset for first cascade near plane
    float depthBias         = 0.002f;   // constant depth bias
    float normalBias        = 0.04f;    // normal-offset bias (world units)
    float cascadeBlendDist  = 0.1f;     // fraction of cascade range for soft blend
    bool  stabilize         = true;     // enable texel snapping (prevents shimmer)
};

// =========================================================================
//  Per-cascade data
// =========================================================================

struct CSMCascade {
    Mat4  lightVP;                      // light-space view-projection
    float splitNear  = 0.0f;           // view-space Z near (positive)
    float splitFar   = 0.0f;           // view-space Z far  (positive)
    int   vpX = 0, vpY = 0;           // viewport origin in atlas
    int   vpW = 0, vpH = 0;           // viewport size
    float worldTexelSize = 0.0f;       // world units per texel (for per-cascade bias scaling)
};

// =========================================================================
//  CascadeShadowMap
// =========================================================================

class CascadeShadowMap {
public:
    static constexpr int kMaxCascades = 4;

    CascadeShadowMap() = default;

    // -----------------------------------------------------------------
    //  Lifecycle
    // -----------------------------------------------------------------

    void init(const CSMConfig& cfg) {
        m_config = cfg;
        m_config.cascadeCount = std::clamp(m_config.cascadeCount, 1, kMaxCascades);
        m_config.splitLambda  = std::clamp(m_config.splitLambda, 0.0f, 1.0f);
        m_atlasW = cfg.cascadeResolution * 2;
        m_atlasH = cfg.cascadeResolution * 2;
    }

    /// Recompute cascade splits and light VP matrices.
    /// Call once per frame before rendering shadow passes.
    ///
    /// @param cam        Main camera (perspective, non-ortho)
    /// @param lightDir   World-space direction FROM light (points toward scene)
    /// @param screenW    Screen width in pixels (for aspect ratio)
    /// @param screenH    Screen height in pixels
    void update(const Camera3D& cam, const Vec3& lightDir, int screenW, int screenH) {
        if (screenW <= 0 || screenH <= 0) return;

        const float aspect = static_cast<float>(screenW) / static_cast<float>(screenH);
        const float fovRad = glm::radians(cam.fov);
        const float nearClip = cam.near_clip;
        const float farClip  = std::min(cam.far_clip, m_config.maxShadowDistance);
        const Vec3  lightDirN = glm::normalize(lightDir);

        // 1. Compute split distances (PSSM)
        computeSplits(nearClip, farClip);

        // 2. Per-cascade: compute frustum slice → light VP
        const int res = m_config.cascadeResolution;
        for (int i = 0; i < m_config.cascadeCount; ++i) {
            CSMCascade& c = m_cascades[i];
            c.splitNear = m_splits[i];
            c.splitFar  = m_splits[i + 1];

            // Frustum corners for this cascade's near/far slice
            std::array<Vec3, 8> corners;
            computeFrustumCorners(cam, aspect, fovRad, c.splitNear, c.splitFar, corners);

            // Compute tight light-space ortho projection with texel snapping
            c.lightVP = computeLightVP(corners, lightDirN, res, i);

            // Atlas viewport (2x2 grid)
            int col = i % 2;
            int row = i / 2;
            c.vpX = col * res;
            c.vpY = row * res;
            c.vpW = res;
            c.vpH = res;
        }
    }

    // -----------------------------------------------------------------
    //  Accessors
    // -----------------------------------------------------------------

    const CSMConfig& config() const { return m_config; }
    CSMConfig& config() { return m_config; }

    int cascadeCount() const { return m_config.cascadeCount; }
    int atlasWidth()   const { return m_atlasW; }
    int atlasHeight()  const { return m_atlasH; }

    const CSMCascade& cascade(int i) const {
        assert(i >= 0 && i < m_config.cascadeCount);
        return m_cascades[i];
    }

    /// Get split distances array (count+1 values: near, split1, ..., far)
    const float* splits() const { return m_splits.data(); }

    /// Get cascade far-Z values packed into vec4 for the shader UBO.
    Vec4 cascadeSplitsVec4() const {
        Vec4 v(0.0f);
        for (int i = 0; i < m_config.cascadeCount; ++i)
            v[i] = m_splits[i + 1];
        return v;
    }

    /// Atlas UV offset for cascade i (in [0,1] range)
    Vec2 atlasOffset(int i) const {
        int col = i % 2;
        int row = i / 2;
        return Vec2(col * 0.5f, row * 0.5f);
    }

    /// Atlas scale (always 0.5 for 2x2 grid)
    static constexpr float kAtlasScale = 0.5f;

    /// Check if CSM is enabled (cascadeCount > 1)
    bool enabled() const { return m_config.cascadeCount > 1; }

private:
    CSMConfig m_config;
    int m_atlasW = 0, m_atlasH = 0;
    std::array<CSMCascade, kMaxCascades> m_cascades;
    std::array<float, kMaxCascades + 1>  m_splits{};

    // -----------------------------------------------------------------
    //  PSSM split computation
    //
    //  Blends logarithmic and linear split distributions:
    //    C_log(i)    = near * (far/near)^(i/N)
    //    C_linear(i) = near + (far-near) * (i/N)
    //    C(i) = lambda * C_log + (1-lambda) * C_linear
    //
    //  Lambda = 0.75 is a good default (matches Unity URP).
    // -----------------------------------------------------------------

    void computeSplits(float nearClip, float farClip) {
        const int N = m_config.cascadeCount;
        const float lambda = m_config.splitLambda;
        const float ratio  = farClip / nearClip;

        m_splits[0] = nearClip + m_config.splitBias;
        for (int i = 1; i < N; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(N);
            float logSplit    = nearClip * std::pow(ratio, t);
            float linearSplit = nearClip + (farClip - nearClip) * t;
            m_splits[i] = lambda * logSplit + (1.0f - lambda) * linearSplit;
        }
        m_splits[N] = farClip;
    }

    // -----------------------------------------------------------------
    //  Frustum corners for a near/far slice
    // -----------------------------------------------------------------

    void computeFrustumCorners(const Camera3D& cam, float aspect, float fovRad,
                               float splitNear, float splitFar,
                               std::array<Vec3, 8>& corners) const {
        Mat4 proj = glm::perspective(fovRad, aspect, splitNear, splitFar);
        Mat4 view = ViewMat(cam);
        Mat4 invVP = glm::inverse(proj * view);

        // NDC corners of the unit cube [-1,1]^3
        static const Vec3 kNDC[8] = {
            Vec3(-1, -1, -1), Vec3( 1, -1, -1), Vec3( 1,  1, -1), Vec3(-1,  1, -1),
            Vec3(-1, -1,  1), Vec3( 1, -1,  1), Vec3( 1,  1,  1), Vec3(-1,  1,  1),
        };

        for (int j = 0; j < 8; ++j) {
            Vec4 p = invVP * Vec4(kNDC[j], 1.0f);
            corners[j] = Vec3(p) / p.w;
        }
    }

    // -----------------------------------------------------------------
    //  Light VP with sphere bounding + texel snapping
    //
    //  Unity URP approach:
    //    1. Compute bounding sphere of frustum corners
    //    2. Build ortho projection from sphere radius (rotation-stable)
    //    3. Snap to texel grid to prevent sub-texel jitter
    // -----------------------------------------------------------------

    Mat4 computeLightVP(const std::array<Vec3, 8>& corners, const Vec3& lightDir,
                        int resolution, int cascadeIdx) {
        // --- 1. Bounding sphere ---
        Vec3 center(0.0f);
        for (const auto& c : corners) center += c;
        center /= 8.0f;

        float radius = 0.0f;
        for (const auto& c : corners) {
            float d = glm::length(c - center);
            radius = std::max(radius, d);
        }

        // Quantize radius to reduce jitter (Unity URP technique)
        radius = std::ceil(radius * 16.0f) / 16.0f;

        // Store world-space texel size for per-cascade bias scaling
        m_cascades[cascadeIdx].worldTexelSize = (radius * 2.0f) / static_cast<float>(resolution);

        // --- 2. Light view matrix ---
        Vec3 lightPos = center - lightDir * radius * 2.0f;

        // Choose up vector that isn't parallel to light direction
        Vec3 up(0, 1, 0);
        if (std::abs(glm::dot(lightDir, up)) > 0.999f)
            up = Vec3(0, 0, 1);

        Mat4 lightView = glm::lookAt(lightPos, center, up);

        // --- 3. Ortho projection enclosing the sphere ---
        Mat4 lightProj = glm::ortho(-radius, radius, -radius, radius,
                                     0.0f, radius * 4.0f);

        Mat4 lightVP = lightProj * lightView;

        // --- 4. Texel snapping ---
        if (m_config.stabilize) {
            float texelSize = (2.0f * radius) / static_cast<float>(resolution);

            // Project origin to find fractional texel offset
            Vec4 originLS = lightVP * Vec4(0, 0, 0, 1);
            float snapX = std::fmod(originLS.x, texelSize);
            float snapY = std::fmod(originLS.y, texelSize);

            // Apply correction
            Mat4 snap = Mat4(1.0f);
            snap[3][0] = -snapX;
            snap[3][1] = -snapY;
            lightVP = snap * lightVP;
        }

        return lightVP;
    }
};

} // namespace spt3d
