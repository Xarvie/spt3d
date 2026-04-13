// spt3d/src/render/PostFXStack.cpp — PostFX effect stack implementation
#include "PostFXStack.h"
#include "PostFXShaderAssembler.h"
#include "GPUDevice.h"

#include <cstring>
#include <algorithm>

namespace spt3d {

const RenderState PostFXStack::kBlitState = {
    BlendMode::Disabled,
    CullFace::None,
    DepthFunc::Always,
    false,
    false,
    true,
    1.0f
};

void PostFXStack::init(GPUDevice* gpu, RTPool* pool) {
    if (!gpu || !pool) return;
    shutdown();

    m_gpu  = gpu;
    m_pool = pool;

    m_blitShader = PostFXShaderAssembler::assemble(gpu, PostFXVariant::Blit);
    if (!m_blitShader.Valid()) {
        Log(LogLvl::Error, "[PostFXStack] Failed to create Blit shader");
        return;
    }

    m_compositeShader = PostFXShaderAssembler::assemble(gpu, PostFXVariant::Composite);
    if (!m_compositeShader.Valid()) {
        Log(LogLvl::Error, "[PostFXStack] Failed to create Composite shader");
        return;
    }

    // Bloom shaders (Phase 3)
    m_bloomThresholdShader = PostFXShaderAssembler::assemble(gpu, PostFXVariant::BloomThreshold);
    if (!m_bloomThresholdShader.Valid()) {
        Log(LogLvl::Error, "[PostFXStack] Failed to create Bloom Threshold shader");
    }

    m_bloomDownsampleShader = PostFXShaderAssembler::assemble(gpu, PostFXVariant::BloomDownsample);
    if (!m_bloomDownsampleShader.Valid()) {
        Log(LogLvl::Error, "[PostFXStack] Failed to create Bloom Downsample shader");
    }

    m_bloomUpsampleShader = PostFXShaderAssembler::assemble(gpu, PostFXVariant::BloomUpsample);
    if (!m_bloomUpsampleShader.Valid()) {
        Log(LogLvl::Error, "[PostFXStack] Failed to create Bloom Upsample shader");
    }

    m_bloomCompositeShader = PostFXShaderAssembler::assemble(gpu, PostFXVariant::BloomComposite);
    if (!m_bloomCompositeShader.Valid()) {
        Log(LogLvl::Error, "[PostFXStack] Failed to create Bloom Composite shader");
    }

    // FXAA shader (Phase 4)
    m_fxaaShader = PostFXShaderAssembler::assemble(gpu, PostFXVariant::FXAA);
    if (!m_fxaaShader.Valid()) {
        Log(LogLvl::Error, "[PostFXStack] Failed to create FXAA shader");
    }

    m_postfxUBO = gpu->createUBO(sizeof(PostFXData));
    if (!m_postfxUBO.Valid()) {
        Log(LogLvl::Error, "[PostFXStack] Failed to create PostFX UBO");
    }

    gpu->bindShader(m_bloomCompositeShader);
    m_locSceneColor = gpu->findUniform("u_sceneColor");
    m_locBloom      = gpu->findUniform("u_bloom");

    gpu->bindShader(m_bloomUpsampleShader);
    m_locInput = gpu->findUniform("u_input");
    m_locBase  = gpu->findUniform("u_base");

    Log(LogLvl::Info, "[PostFXStack] Initialized (Phase 4: Blit + Composite + Bloom + FXAA)");
}

void PostFXStack::shutdown() {
    if (!m_gpu) return;

    PostFXShaderAssembler::clearCache(m_gpu);

    if (m_postfxUBO.Valid()) {
        m_gpu->destroyUBO(m_postfxUBO);
        m_postfxUBO = kNullUBO;
    }

    auto destroyIfValid = [this](ShaderHandle& h) {
        if (h.Valid()) { m_gpu->destroyShader(h); h = kNullShader; }
    };
    destroyIfValid(m_blitShader);
    destroyIfValid(m_compositeShader);
    destroyIfValid(m_bloomThresholdShader);
    destroyIfValid(m_bloomDownsampleShader);
    destroyIfValid(m_bloomUpsampleShader);
    destroyIfValid(m_bloomCompositeShader);
    destroyIfValid(m_fxaaShader);

    m_pool = nullptr;
    m_gpu = nullptr;

    std::memset(m_enabled, 0, sizeof(m_enabled));
    m_active = false;
}

void PostFXStack::setActive(bool active) {
    m_active = active;
}

void PostFXStack::setEnabled(PostFXType type, bool enabled) {
    int idx = static_cast<int>(type);
    if (idx >= 0 && idx < static_cast<int>(PostFXType::Count)) {
        m_enabled[idx] = enabled;
    }
}

bool PostFXStack::isEnabled(PostFXType type) const {
    int idx = static_cast<int>(type);
    if (idx >= 0 && idx < static_cast<int>(PostFXType::Count)) {
        return m_enabled[idx];
    }
    return false;
}

bool PostFXStack::needsSceneRT() const {
    if (!m_active) return false;

    for (int i = 0; i < static_cast<int>(PostFXType::Count); ++i) {
        if (m_enabled[i]) return true;
    }
    return false;
}

Fmt PostFXStack::sceneRTFormat() const {
    if (!m_active) return Fmt::RGBA8;

    if (isEnabled(PostFXType::Bloom) || isEnabled(PostFXType::ToneMap)) {
        return Fmt::RGBA16F;
    }
    return Fmt::RGBA8;
}

void PostFXStack::execute(RTHandle sceneRT, int screenW, int screenH,
                          RTHandle outputRT, float time) {
    Log(LogLvl::Debug, "[PostFX::execute] sceneRT.Valid=%d outputRT.Valid=%d %dx%d",
        (int)sceneRT.Valid(), (int)outputRT.Valid(), screenW, screenH);
    if (!m_gpu || !sceneRT.Valid()) { Log(LogLvl::Warn, "[PostFX::execute] early-return: gpu=%p sceneRT.Valid=%d", (void*)m_gpu, (int)sceneRT.Valid()); return; }
    if (!m_active) { Log(LogLvl::Warn, "[PostFX::execute] early-return: not active"); return; }
    if (!m_blitShader.Valid()) { Log(LogLvl::Warn, "[PostFX::execute] early-return: blit shader invalid"); return; }

    // Use small accumulated time for grain animation to avoid float precision issues.
    // Large epoch-based time values (e.g. steady_clock) cause banding in the grain
    // hash function: sin(uv*k + t) * 43758 loses spatial variation at t >> 1000.
    m_frameTime += 0.016f;

    // Upload PostFXData UBO at full resolution for the first pass.
    // Bloom will re-upload at half-resolution for its passes,
    // then we restore full-resolution after bloom completes.
    uploadPostFXUBO(screenW, screenH, m_frameTime);

    bool hasEffects = needsSceneRT();

    if (!hasEffects) {
        blitFullscreen(m_blitShader, sceneRT, outputRT, screenW, screenH);
    } else {
        RTHandle currentRT = sceneRT;

        bool needBloom = isEnabled(PostFXType::Bloom) &&
                         m_bloomThresholdShader.Valid() &&
                         m_bloomDownsampleShader.Valid() &&
                         m_bloomUpsampleShader.Valid() &&
                         m_bloomCompositeShader.Valid();

        if (needBloom) {
            RTHandle bloomRT = bloomPass(sceneRT, screenW, screenH);

            // Composite bloom onto scene: scene + bloom * intensity → new RT
            if (bloomRT.Valid()) {
                RTHandle bloomedScene = m_pool->acquire(screenW, screenH, Fmt::RGBA16F);
                if (bloomedScene.Valid()) {
                    m_gpu->bindRT(bloomedScene);
                    m_gpu->setViewport(0, 0, screenW, screenH);
                    m_gpu->setScissor(0, 0, 0, 0);
                    m_gpu->bindShader(m_bloomCompositeShader);

                    TexHandle sceneTex = m_gpu->getRTColorTexture(sceneRT);
                    TexHandle bloomTex = m_gpu->getRTColorTexture(bloomRT);
                    if (sceneTex.Valid()) m_gpu->bindTexture(0, sceneTex);
                    if (bloomTex.Valid()) m_gpu->bindTexture(1, bloomTex);

                    if (m_locSceneColor != UINT16_MAX) m_gpu->setUniform(m_locSceneColor, 0);
                    if (m_locBloom      != UINT16_MAX) m_gpu->setUniform(m_locBloom,      1);

                    m_gpu->drawFullscreenTriangle();

                    currentRT = bloomedScene;
                }
            }

            uploadPostFXUBO(screenW, screenH, m_frameTime);
        }

        bool needComposite = isEnabled(PostFXType::ToneMap) ||
                             isEnabled(PostFXType::Vignette) ||
                             isEnabled(PostFXType::ColorGrade) ||
                             isEnabled(PostFXType::FilmGrain);

        bool needFXAA = isEnabled(PostFXType::FXAA) &&
                        m_fxaaShader.Valid();

        // Determine final destination:
        //   If FXAA is active → Composite/Blit → tempRT → FXAA → outputRT
        //   Otherwise         → Composite/Blit → outputRT directly
        RTHandle preFXAART = {};
        if (needFXAA) {
            Fmt fxaaFmt = (sceneRTFormat() == Fmt::RGBA16F) ? Fmt::RGBA16F : Fmt::RGBA8;
            preFXAART = m_pool->acquire(screenW, screenH, fxaaFmt);
        }

        RTHandle compositeDest = needFXAA ? preFXAART : outputRT;

        if (needComposite && m_compositeShader.Valid()) {
            compositePass(currentRT, compositeDest, screenW, screenH);
        } else {
            blitFullscreen(m_blitShader, currentRT, compositeDest, screenW, screenH);
        }

        // Phase 4: FXAA — must be last step before output
        if (needFXAA && preFXAART.Valid()) {
            fxaaPass(preFXAART, outputRT, screenW, screenH);
        }
    }

    if (m_pool) {
        m_pool->releaseAll();
    }
}

void PostFXStack::uploadPostFXUBO(int w, int h, float time) {
    if (!m_gpu || !m_postfxUBO.Valid()) return;

    PostFXData data{};
    data.exposure          = m_params.exposure;
    data.toneMapMode       = static_cast<float>(m_params.toneMapMode);

    data.bloomParams       = Vec4(m_params.bloomThreshold,
                                   m_params.bloomIntensity,
                                   m_params.bloomRadius,
                                   0.0f);

    data.vignetteIntensity   = m_params.vignetteIntensity;
    data.vignetteSmoothness  = m_params.vignetteSmoothness;

    data.brightness        = m_params.brightness;
    data.contrast          = m_params.contrast;
    data.saturation        = m_params.saturation;
    data.colorBalance      = Vec4(m_params.colorBalance, 0.0f);

    data.fxaaParams        = Vec4(m_params.fxaaSpanMax,
                                   m_params.fxaaReduceMin,
                                   m_params.fxaaReduceMul,
                                   0.0f);

    data.grainIntensity    = m_params.grainIntensity;
    data.grainSize         = m_params.grainSize;
    data.time              = time;

    data.screenParams      = Vec4(static_cast<float>(w),
                                   static_cast<float>(h),
                                   1.0f / static_cast<float>(w),
                                   1.0f / static_cast<float>(h));

    m_gpu->updateUBO(m_postfxUBO, 0, &data, sizeof(PostFXData));
    m_gpu->bindUBO(m_postfxUBO, static_cast<uint8_t>(UBOSlot::PostFXData));
}

// Blit a single-input shader to a render target using a fullscreen triangle.
// Applies kBlitState (no depth/test/blend, no cull) to ensure correct output
// regardless of prior GL state. This is critical because 3D passes may leave
// depth test or blend enabled, which would block the fullscreen triangle.
void PostFXStack::blitFullscreen(ShaderHandle shader, RTHandle input, RTHandle output,
                                  int vpW, int vpH) {
    if (!m_gpu || !shader.Valid() || !input.Valid()) return;

    m_gpu->applyState(kBlitState);

    m_gpu->bindRT(output);
    m_gpu->setViewport(0, 0, vpW, vpH);
    m_gpu->setScissor(0, 0, 0, 0);

    m_gpu->bindShader(shader);

    TexHandle inputTex = m_gpu->getRTColorTexture(input);
    if (inputTex.Valid()) {
        m_gpu->bindTexture(0, inputTex);
    }

    m_gpu->drawFullscreenTriangle();
}

void PostFXStack::compositePass(RTHandle input, RTHandle output, int w, int h) {
    blitFullscreen(m_compositeShader, input, output, w, h);
}

// =========================================================================
//  FXAA Pass — Fast Approximate Anti-Aliasing (Phase 4)
//
//  Runs as the final post-processing step.
//  Reads from composited scene RT, writes anti-aliased result to outputRT.
// =========================================================================

void PostFXStack::fxaaPass(RTHandle input, RTHandle output, int w, int h) {
    blitFullscreen(m_fxaaShader, input, output, w, h);
}

// =========================================================================
//  Bloom Pass — Dual-filter Kawase blur (Phase 3)
//
//  Algorithm:
//    1. Threshold: Extract bright pixels from sceneRT → half-res RT (R11G11B10F)
//    2. Downsample chain: Apply Kawase blur + downsample N times
//       Level 0: half-res (from threshold)
//       Level 1: quarter-res
//       Level 2: eighth-res
//       ...
//    3. Upsample chain: Reverse, applying Kawase blur + upsample + additive blend
//       Final result is accumulated bloom texture
//
//  Performance optimizations:
//    - Half-resolution for all intermediate RTs (~75% bandwidth savings)
//    - R11G11B10F format (4 bytes/pixel vs 8 for RGBA16F)
//    - Kawase blur combines downsample+blur or upsample+blur in one pass
// =========================================================================

RTHandle PostFXStack::bloomPass(RTHandle sceneRT, int screenW, int screenH) {
    if (!m_gpu || !sceneRT.Valid()) return kNullRT;
    if (!m_pool) return kNullRT;

    int iterations = m_params.bloomIterations;
    iterations = std::max(iterations, 2);   // Minimum 2 iterations
    iterations = std::min(iterations, 6);   // Maximum 6 iterations

    int curW = screenW;
    int curH = screenH;

    // Step 1: Threshold — extract bright pixels → half-res RT
    // R11G11B10F: 4 bytes/pixel vs 8 for RGBA16F; bloom needs no alpha channel.
    // Requires same EXT_color_buffer_float as RGBA16F — no extra compat cost.
    RTHandle brightRT = m_pool->acquireHalf(screenW, screenH, Fmt::R11G11B10F, Fmt::Invalid);
    if (!brightRT.Valid()) return kNullRT;

    int halfW = (screenW + 1) / 2;
    int halfH = (screenH + 1) / 2;

    blitFullscreen(m_bloomThresholdShader, sceneRT, brightRT, halfW, halfH);
    curW = halfW;
    curH = halfH;

    // Step 2: Downsample chain (Kawase blur + downsample)
    // Store each level in an array for the upsample phase
    static constexpr int kMaxLevels = 6;
    RTHandle downsampleRTs[kMaxLevels];
    downsampleRTs[0] = brightRT;

    for (int i = 1; i < iterations; ++i) {
        int nextW = (curW + 1) / 2;
        int nextH = (curH + 1) / 2;

        RTHandle downRT = m_pool->acquire(nextW, nextH, Fmt::R11G11B10F, Fmt::Invalid);
        if (!downRT.Valid()) break;

        // Update UBO with current resolution for texelSize calculation
        uploadPostFXUBO(curW, curH, m_frameTime);

        blitFullscreen(m_bloomDownsampleShader, downsampleRTs[i - 1], downRT, nextW, nextH);

        downsampleRTs[i] = downRT;
        curW = nextW;
        curH = nextH;
    }

    // Step 3: Upsample chain (Kawase blur + upsample + additive blend)
    // Start from the coarsest level and work backwards
    RTHandle accumulatedRT = downsampleRTs[iterations - 1];

    // Track the resolution at each downsample level for reverse lookup
    int levelW[kMaxLevels];
    int levelH[kMaxLevels];
    levelW[0] = halfW;
    levelH[0] = halfH;
    for (int i = 1; i < iterations; ++i) {
        levelW[i] = (levelW[i-1] + 1) / 2;
        levelH[i] = (levelH[i-1] + 1) / 2;
    }

    for (int i = iterations - 2; i >= 0; --i) {
        // Current finer level resolution
        int finerW = levelW[i];
        int finerH = levelH[i];

        // Allocate output RT at the finer resolution
        RTHandle upRT = m_pool->acquire(finerW, finerH, Fmt::R11G11B10F, Fmt::Invalid);
        if (!upRT) break;

        // Update UBO with current resolution
        uploadPostFXUBO(finerW, finerH, m_frameTime);

        m_gpu->applyState(kBlitState);

        m_gpu->bindRT(upRT);
        m_gpu->setViewport(0, 0, finerW, finerH);
        m_gpu->setScissor(0, 0, 0, 0);
        m_gpu->bindShader(m_bloomUpsampleShader);

        TexHandle inputTex = m_gpu->getRTColorTexture(downsampleRTs[i]);
        TexHandle baseTex = m_gpu->getRTColorTexture(accumulatedRT);
        if (inputTex.Valid()) m_gpu->bindTexture(0, inputTex);
        if (baseTex.Valid()) m_gpu->bindTexture(1, baseTex);

        // Explicitly bind samplers to correct texture units
        if (m_locInput != UINT16_MAX) m_gpu->setUniform(m_locInput, 0);
        if (m_locBase  != UINT16_MAX) m_gpu->setUniform(m_locBase,  1);

        m_gpu->drawFullscreenTriangle();

        accumulatedRT = upRT;
    }

    // Return final accumulated bloom RT for compositing
    return accumulatedRT;
}

} // namespace spt3d
