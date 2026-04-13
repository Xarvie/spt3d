#pragma once

#include "../Types.h"
#include "../Handle.h"
#include "GPUParticleData.h"
#include "GPUDevice.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace spt3d {

// =========================================================================
//  GPUParticleSystem — Transform-Feedback GPU particle emitter
//
//  Lifecycle:
//    1. Construct, call init() with a GPUDevice and Config.
//    2. Each frame: call update(dt) during tick, render() fires automatically
//       via onPassEnd on the geometry pass (see demo.cpp).
//    3. Optional: setEmitterParams(), setEmitterShape(), setParamCurves(),
//       setColorGradient() to tune behaviour at runtime.
//    4. Call shutdown() (or let destructor handle it) when done.
//
//  UBO slots used:
//    Binding 4 (UBOSlot::ParticleData) — ParticleEmitterData, update pass only
//    Binding 0 (UBOSlot::FrameData)    — FrameData, render pass (bound by Renderer)
// =========================================================================

class GPUParticleSystem {
public:
    struct Config {
        uint32_t     maxParticles  = 16384;
        bool         additiveBlend = true;
        TexHandle    albedoTexture;
        EmitterShape emitterShape  = EmitterShape::Point;
        Vec3         emitterSize   = Vec3(1.0f);
    };

    GPUParticleSystem();
    ~GPUParticleSystem();

    GPUParticleSystem(const GPUParticleSystem&)            = delete;
    GPUParticleSystem& operator=(const GPUParticleSystem&) = delete;

    bool init(GPUDevice* gpu, const Config& config);
    void shutdown();
    bool isValid() const { return m_valid; }

    // --- Per-frame ---
    void update(float deltaTime);
    void render(const Mat4& view);

    // --- Emitter configuration ---
    void setEmitterParams(const ParticleEmitterData& params);
    void setEmitterPosition(const Vec3& pos);
    void setForce(const Vec3& force);
    void setTime(float time);
    void setEmitterShape(EmitterShape shape, const Vec3& size = Vec3(1.0f));

    // --- P0 features ---
    void setDamping(float damping);
    void setEmissionRate(float particlesPerSec);
    void setSimulationSpace(SimulationSpace space);
    void setPaused(bool paused);
    void burst(uint32_t count);

    // --- Param-texture overrides (baked to GPU lookup textures) ---
    void setParamCurves(const ParticleParamCurve& sizeCurve,
                        const ParticleParamCurve& velocityCurve);
    void setColorGradient(const ParticleParamGradient& gradient);
    void enableParamTextures(bool enable);

    // --- Queries ---
    uint32_t getMaxParticles() const { return m_maxParticles; }

private:
    bool createBuffers();
    bool createShaders();
    bool createVAOs();
    bool createParamTextures();

    std::vector<uint8_t> bakeCurveRow(uint32_t width, const ParticleParamCurve& curve);
    void bakeParamTexture(const ParticleParamCurve& sizeCurve,
                          const ParticleParamCurve& velocityCurve,
                          const ParticleParamGradient& gradient);

    GPUDevice* m_gpu     = nullptr;
    bool       m_valid   = false;

    // Ping-pong particle VBOs + Transform Feedback object
    uint32_t m_vboA      = 0;
    uint32_t m_vboB      = 0;
    uint32_t m_readIndex = 0;
    uint32_t m_tf        = 0;

    // VAOs
    uint32_t m_updateVAO = 0;
    uint32_t m_renderVAO = 0;
    uint32_t m_quadVBO   = 0;

    // Shader programs (raw GL, not going through ShaderAssembler)
    uint32_t m_updateProgram = 0;
    uint32_t m_renderProgram = 0;

    // Cached uniform location (render shader only; update uses UBO)
    int32_t m_viewLoc = -1;

    // Emitter state UBO (UBOSlot::ParticleData, binding 4)
    UBOHandle          m_emitterUBO;
    ParticleEmitterData m_emitterData;

    // Param look-up texture (256×2 RGBA8, slot 1)
    TexHandle m_paramTex;

    // Cached curve/gradient data for partial re-bake
    ParticleParamCurve    m_sizeCurve     = ParticleParamCurve::Linear(0.0f, 1.0f);
    ParticleParamCurve    m_velocityCurve = ParticleParamCurve::Constant(1.0f);
    ParticleParamGradient m_colorGradient;

    // Per-instance config
    TexHandle m_albedoTexture;
    uint32_t  m_maxParticles  = 16384;
    bool      m_additiveBlend = true;
};

} // namespace spt3d
