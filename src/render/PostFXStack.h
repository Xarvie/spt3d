// spt3d/src/render/PostFXStack.h — Post-processing effect stack manager
// [THREAD: main] — Single-threaded access, no synchronization needed.
//
// Design:
//   PostFXStack manages a stack of fullscreen post-processing effects.
//   In Phase 1, it only supports Blit passthrough (no visual effects).
//   Later phases add Bloom, Tone Mapping, FXAA, etc.
//
//   Integration with Renderer:
//     1. Renderer checks needsSceneRT() to decide if it should render
//        geometry to an off-screen RT instead of the screen.
//     2. After geometry passes complete, Renderer calls execute()
//        to run the PostFX chain (blit sceneRT → screen/outputRT).
//
//   Execution order (hardcoded, optimal for mobile):
//     Phase 1: [Blit passthrough]
//     Phase 2: [Composite (tone+vignette+grade+grain)]
//     Phase 3: [Bloom] → [Composite]
//     Phase 4: [Bloom] → [Composite] → [FXAA]
#pragma once

#include "../Handle.h"
#include "../Types.h"
#include "RTPool.h"
#include "UBOLayouts.h"

#include <cstdint>

namespace spt3d {

class GPUDevice;

// =========================================================================
//  PostFX effect types
// =========================================================================

enum class PostFXType : uint8_t {
    ToneMap     = 0,
    Bloom       = 1,
    Vignette    = 2,
    ColorGrade  = 3,
    FXAA        = 4,
    FilmGrain   = 5,
    Count
};

// =========================================================================
// Per-effect parameters (CPU-side; converted to PostFXData for GPU upload)
// =========================================================================

struct PostFXParams {
    uint8_t toneMapMode = 0;
    float   exposure    = 1.0f;

    float   bloomThreshold  = 1.0f;
    float   bloomIntensity  = 0.8f;
    float   bloomRadius     = 0.5f;
    int     bloomIterations = 4;

    float   vignetteIntensity = 0.3f;
    float   vignetteSmoothness = 0.4f;

    float   brightness = 0.0f;
    float   contrast   = 1.0f;
    float   saturation = 1.0f;
    Vec3    colorBalance = Vec3(1.0f);

    float   fxaaSpanMax    = 8.0f;
    float   fxaaReduceMin  = 1.0f / 128.0f;
    float   fxaaReduceMul  = 1.0f / 8.0f;

    float   grainIntensity = 0.05f;
    float   grainSize      = 1.6f;
};

// =========================================================================
//  PostFXStack
// =========================================================================

class PostFXStack {
public:
    PostFXStack() = default;
    ~PostFXStack() { shutdown(); }

    PostFXStack(const PostFXStack&) = delete;
    PostFXStack& operator=(const PostFXStack&) = delete;

    // -----------------------------------------------------------------
    //  Lifecycle
    // -----------------------------------------------------------------

    /// Initialize the stack. Must be called after GPUDevice::init().
    void init(GPUDevice* gpu, RTPool* pool);

    /// Release all resources. Safe to call multiple times.
    void shutdown();

    // -----------------------------------------------------------------
    //  Activation
    // -----------------------------------------------------------------

    /// Enable/disable the entire PostFX stack.
    /// When disabled, Renderer renders directly to screen (no overhead).
    void setActive(bool active);

    /// Check if the stack is active.
    bool isActive() const { return m_active; }

    // -----------------------------------------------------------------
    //  Effect enable/disable (for future phases)
    // -----------------------------------------------------------------

    /// Enable/disable a specific effect.
    void setEnabled(PostFXType type, bool enabled);

    /// Check if a specific effect is enabled.
    bool isEnabled(PostFXType type) const;

    // -----------------------------------------------------------------
    //  Parameters
    // -----------------------------------------------------------------

    /// Get mutable params (modify between frames).
    PostFXParams& params() { return m_params; }

    /// Get const params.
    const PostFXParams& params() const { return m_params; }

    // -----------------------------------------------------------------
    //  Scene RT queries (used by Renderer)
    // -----------------------------------------------------------------

    /// Check if any effect is enabled (used by Renderer to decide
    /// whether to render scene to off-screen RT or directly to screen).
    bool needsSceneRT() const;

    /// Returns the recommended scene RT format.
    /// If bloom or tone mapping is enabled → RGBA16F (HDR pipeline).
    /// Otherwise → RGBA8 (LDR pipeline, saves bandwidth).
    Fmt sceneRTFormat() const;

    // -----------------------------------------------------------------
    //  Execution
    // -----------------------------------------------------------------

    /// Execute all enabled effects.
    /// Reads from sceneRT, writes final result to outputRT (kNullRT = screen).
    /// Called by Renderer::endFrame() after geometry passes complete.
    ///
    /// @param sceneRT   The RT containing the rendered scene
    /// @param screenW   Screen width in pixels
    /// @param screenH   Screen height in pixels
    /// @param outputRT  Final destination (kNullRT = default framebuffer)
    /// @param time      Current frame time (for grain animation, seconds)
    void execute(RTHandle sceneRT, int screenW, int screenH,
                 RTHandle outputRT = {}, float time = 0.0f);

private:
    GPUDevice*  m_gpu  = nullptr;
    RTPool*     m_pool = nullptr;

    PostFXParams m_params;
    bool m_enabled[static_cast<int>(PostFXType::Count)] = {};
    bool m_active = true;

    ShaderHandle m_blitShader;
    ShaderHandle m_compositeShader;
    ShaderHandle m_bloomThresholdShader;
    ShaderHandle m_bloomDownsampleShader;
    ShaderHandle m_bloomUpsampleShader;
    ShaderHandle m_bloomCompositeShader;  // sceneRT + bloomRT → output
    ShaderHandle m_fxaaShader;             // anti-aliasing (Phase 4)
    UBOHandle    m_postfxUBO;
    // Accumulated time for grain animation. Intentionally kept small (starts at 0,
    // += 0.016 per frame). DO NOT replace with system/epoch clock time — large
    // values (t >> 1000) break the GrainNoise float hash and produce banding stripes.
    float        m_frameTime = 0.0f;

    uint16_t m_locSceneColor = UINT16_MAX;
    uint16_t m_locBloom      = UINT16_MAX;
    uint16_t m_locInput      = UINT16_MAX;
    uint16_t m_locBase       = UINT16_MAX;

    void uploadPostFXUBO(int w, int h, float time);
    void blitFullscreen(ShaderHandle shader, RTHandle input, RTHandle output,
                        int vpW, int vpH);
    void compositePass(RTHandle input, RTHandle output, int w, int h);
    RTHandle bloomPass(RTHandle sceneRT, int screenW, int screenH);
    void fxaaPass(RTHandle input, RTHandle output, int w, int h);

    static const RenderState kBlitState;
};

} // namespace spt3d
