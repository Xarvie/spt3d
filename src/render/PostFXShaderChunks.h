// spt3d/src/render/PostFXShaderChunks.h — GLSL shader code for PostFX effects
// [THREAD: main]
//
// Contains GLSL source strings for all PostFX shader variants.
// Follows the same pattern as ShaderChunks.h — static const char* literals.
//
// Usage:
//   PostFXShaderAssembler assembles these chunks into full shader programs.
//   Each variant selects the appropriate fragment shader chunk.
#pragma once

namespace spt3d {

struct PostFXShaderChunks {
    // -----------------------------------------------------------------
    //  Shared Fullscreen Vertex Shader (all PostFX passes use this)
    //
    //  Generates a fullscreen triangle from gl_VertexID (0, 1, 2).
    //  No vertex buffer needed — uses GPUDevice::getDummyVAO().
    //  Draw with glDrawArrays(GL_TRIANGLES, 0, 3).
    // -----------------------------------------------------------------

    static const char* const kFullscreenVS;

    // -----------------------------------------------------------------
    //  Shared PostFXData UBO Block Declaration
    //
    //  All PostFX fragment shaders share the same UBO layout.
    //  This constant is concatenated into each FS to avoid copy-paste drift.
    // -----------------------------------------------------------------

    static const char* const kPostFXUBOBlock;

    // -----------------------------------------------------------------
    //  Tone Mapping Functions (used by Composite FS)
    // -----------------------------------------------------------------

    /// ACES Filmic tone mapping curve (industry standard).
    /// Good highlight rolloff, suitable for HDR → LDR conversion.
    static const char* const kACESToneMap;

    /// Reinhard tone mapping (simple, cheap).
    /// Formula: color / (1 + color)
    static const char* const kReinhardToneMap;

    /// Uncharted 2 filmic tone mapping (film-like response).
    /// More contrasty than ACES, good for game visuals.
    static const char* const kUncharted2ToneMap;

    // -----------------------------------------------------------------
    //  Fragment Shaders
    // -----------------------------------------------------------------

    /// Composite pass: Tone Map + Vignette + Color Grade + Film Grain + Gamma.
    /// All in ONE pass — biggest mobile optimization (saves 3 fullscreen RT reads/writes).
    ///
    /// Input:  sampler2D u_sceneColor (HDR or LDR)
    /// Output: fragColor (LDR, RGBA8) with luma in alpha (for FXAA in Phase 4)
    static const char* const kCompositeFS;

    // -----------------------------------------------------------------
    //  Utility Functions
    // -----------------------------------------------------------------

    /// Animated noise function for film grain effect.
    /// Uses sin-based hash for deterministic pseudo-randomness.
    static const char* const kFilmGrainNoise;

    // -----------------------------------------------------------------
    //  Bloom Shaders (Phase 3 — Dual-filter Kawase blur)
    // -----------------------------------------------------------------

    /// Brightness extraction + threshold + downsample to half-res.
    /// Input:  sampler2D u_sceneColor (HDR, RGBA16F)
    /// Output: fragColor (bright pixels only, R11G11B10F or RGBA16F half-res)
    ///
    /// Pixels with luminance > threshold are kept (with soft knee).
    static const char* const kBloomThresholdFS;

    /// Kawase blur downsample pass (4-tap).
    /// Dual-filter blur: combines downsample + blur in one pass.
    /// Input:  sampler2D u_input (bloom texture from previous iteration)
    /// Output: fragColor (blurred, same resolution as input)
    static const char* const kBloomDownsampleFS;

    /// Kawase blur upsample pass (tent filter + additive blend).
    /// Combines upsample + blur in one pass.
    /// Input:  sampler2D u_input (blurred bloom from current level)
    ///         sampler2D u_base  (accumulated bloom from next coarser level)
    /// Output: fragColor (upsampled + accumulated)
    static const char* const kBloomUpsampleFS;

    /// Bloom composite: add bloom result to scene.
    /// Input:  sampler2D u_sceneColor (original scene)
    ///         sampler2D u_bloom     (accumulated bloom from upsample chain)
    /// Output: fragColor = scene + bloom * intensity
    static const char* const kBloomCompositeFS;

    // -----------------------------------------------------------------
    //  Anti-Aliasing (Phase 4 — FXAA)
    // -----------------------------------------------------------------

    /// FXAA 3.11 Quality 12 — Fast Approximate Anti-Aliasing.
    ///
    /// Luma-based edge detection + local contrast blending.
    /// ~9 texture samples/pixel (Quality 12 preset).
    ///
    /// Input:  sampler2D u_sceneColor (LDR, RGBA8 with luma in alpha from Composite pass)
    ///         (Option A: reads texel.a as pre-computed luminance)
    /// Output: fragColor (anti-aliased result)
    static const char* const kFXAAFS;
};

} // namespace spt3d
