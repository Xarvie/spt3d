// spt3d/src/render/UBOLayouts.h — UBO block definitions (std140 layout)
//
// CSM Extension:
//   FrameData is extended with cascade VP matrices and split distances.
//   Non-CSM shaders only read the first 224 bytes (original layout).
//   CSM shaders read the full struct. Both share the same UBO buffer.
//
// IMPORTANT: Any layout change here MUST be mirrored in
// ShaderAssembler::generateUniformBlocks() — the GLSL std140 declaration.
#pragma once

#include "../Types.h"
#include "../Handle.h"

#include <cstdint>

namespace spt3d {

using UBOHandle = detail::HandleT<detail::UBOTag>;
inline constexpr UBOHandle kNullUBO{};

enum class UBOSlot : uint8_t {
    FrameData    = 0,
    MaterialData = 1,
    SkinningData = 2,
    PostFXData   = 3,
    ParticleData = 4,
    Count
};

constexpr uint32_t kMaxUBOSizeBytes = 16384;

// Maximum cascades supported by the UBO layout.
static constexpr int kMaxCSMCascades = 4;

// =========================================================================
//  FrameData — per-frame constants (std140, binding point 0)
//
//  Layout (byte offsets, verified against GLSL std140 rules):
//
//  [Original section: 0–207, sizeof rounds to 224 for non-CSM shaders]
//    0:   mat4  viewProj
//    64:  mat4  lightVP          (= cascadeVP[0] for CSM)
//    128: vec3  cameraPos + pad
//    144: vec3  lightDir + pad
//    160: vec3  lightColor + pad
//    176: vec3  ambient + pad
//    192: float shadowBias
//    196: float shadowNormalBias
//    200: float time
//    204: float cascadeCount     (0/1 = single shadow, 2–4 = CSM)
//
//  [CSM extension: 208–415]
//    208: mat4  cascadeVP[3]     (cascades 1, 2, 3; cascade 0 = lightVP)
//    400: vec4  cascadeSplits    (view-space Z far boundary per cascade)
//
//  Total: 416 bytes (fits in 16KB UBO with massive headroom)
// =========================================================================

struct alignas(16) FrameData {
    // --- Original fields (backward-compatible layout) ---
    Mat4 viewProj;                    // offset 0
    Mat4 lightVP;                     // offset 64  (= cascadeVP[0])

    Vec3 cameraPos;                   // offset 128
    float _pad_cameraPos;             // offset 140

    Vec3 lightDir;                    // offset 144
    float _pad_lightDir;              // offset 156

    Vec3 lightColor;                  // offset 160
    float _pad_lightColor;            // offset 172

    Vec3 ambient;                     // offset 176
    float _pad_ambient;               // offset 188

    float shadowBias;                 // offset 192
    float shadowNormalBias;           // offset 196
    float time;                       // offset 200
    float cascadeCount;               // offset 204 (float for GLSL compat)

    // --- CSM extension ---
    // cascadeVP[0..2] = cascades 1, 2, 3 (cascade 0 is lightVP above).
    // In std140, mat4 has alignment 16; offset 208 = 13*16, aligned. ✓
    Mat4 cascadeVP[3];                // offset 208–399

    // View-space Z far distance for each cascade.
    // Fragment shader compares depth against these to select cascade.
    Vec4 cascadeSplits;               // offset 400–415
};

static_assert(sizeof(FrameData) == 416, "FrameData std140 layout mismatch (expected 416)");
static_assert(sizeof(FrameData) <= kMaxUBOSizeBytes, "FrameData exceeds 16KB UBO limit");

// =========================================================================
//  MaterialData — per-material constants (std140, binding point 1)
// =========================================================================

struct alignas(16) MaterialData {
    Vec4 baseColor;

    Vec3 emissive;
    float _pad_emissive;

    float alphaCutoff;
    float shininess;
    float metallic;
    float roughness;

    Vec2 tiling;
    Vec2 offset;

    float _pad_tail[2];
};
static_assert(sizeof(MaterialData) == 80, "MaterialData std140 layout mismatch (expected 80)");
static_assert(sizeof(MaterialData) <= kMaxUBOSizeBytes, "MaterialData exceeds 16KB UBO limit");

inline bool operator==(const MaterialData& a, const MaterialData& b) {
    return a.baseColor  == b.baseColor  &&
           a.emissive   == b.emissive   &&
           a.alphaCutoff == b.alphaCutoff &&
           a.shininess  == b.shininess  &&
           a.metallic   == b.metallic   &&
           a.roughness  == b.roughness  &&
           a.tiling     == b.tiling     &&
           a.offset     == b.offset;
}
inline bool operator!=(const MaterialData& a, const MaterialData& b) { return !(a == b); }

// =========================================================================
//  SkinningData — joint matrices (std140, binding point 2)
// =========================================================================

constexpr uint8_t kMaxSkinMatrices = 192;

struct alignas(16) SkinningData {
    Mat4 skinMatrix[kMaxSkinMatrices];
};
static_assert(sizeof(SkinningData) == kMaxSkinMatrices * sizeof(Mat4),
              "SkinningData size mismatch");
static_assert(sizeof(SkinningData) <= kMaxUBOSizeBytes,
              "SkinningData exceeds WebGL2 16KB UBO limit (16384 bytes)");
static_assert(kMaxSkinMatrices * sizeof(Mat4) <= kMaxUBOSizeBytes,
              "kMaxSkinMatrices too large for 16KB UBO");

// =========================================================================
//  PostFXData — post-processing parameters (std140, binding point 3)
//
//  Layout (byte offsets, verified against GLSL std140 rules):
//
//  Total: 128 bytes
// =========================================================================

struct alignas(16) PostFXData {
    // Tone mapping
    float exposure;            // offset 0
    float toneMapMode;         // offset 4  (float for GLSL compat: 0=ACES, 1=Reinhard, 2=Uncharted2)
    float _pad0[2];            // offset 8

    // Bloom
    Vec4  bloomParams;         // offset 16  (x=threshold, y=intensity, z=radius, w=unused)

    // Vignette
    float vignetteIntensity;   // offset 32
    float vignetteSmoothness;  // offset 36
    float _pad1[2];            // offset 40

    // Color grading
    float brightness;          // offset 48
    float contrast;            // offset 52
    float saturation;          // offset 56
    float _pad2;               // offset 60

    Vec4  colorBalance;        // offset 64  (.rgb = balance, .a = unused)

    // FXAA
    Vec4  fxaaParams;          // offset 80  (x=spanMax, y=reduceMin, z=reduceMul, w=unused)

    // Film grain
    float grainIntensity;      // offset 96
    float grainSize;           // offset 100
    // PRECISION WARNING: must be small (< ~100). Passing large epoch-based time
    // (e.g. steady_clock seconds since boot) causes float precision loss in the
    // GrainNoise hash — sin(A+t)*43758 quantizes at t>>1000, producing banding
    // stripes across the screen. Use app-relative accumulated time (e.g. += 0.016/frame).
    float time;                // offset 104  (for grain animation)
    float _pad3;               // offset 108

    // Screen info
    Vec4  screenParams;        // offset 112  (x=width, y=height, z=1/width, w=1/height)
};

static_assert(sizeof(PostFXData) == 128, "PostFXData std140 layout mismatch (expected 128)");
static_assert(sizeof(PostFXData) <= kMaxUBOSizeBytes, "PostFXData exceeds 16KB UBO limit");

} // namespace spt3d
