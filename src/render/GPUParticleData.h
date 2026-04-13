#pragma once

#include "../Types.h"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace spt3d {

// =========================================================================
//  EmitterShape
// =========================================================================

enum class EmitterShape : uint32_t {
    Point  = 0,
    Sphere = 1,
    Box    = 2,
    Cone   = 3,
};

enum class SimulationSpace : uint32_t {
    World = 0,
    Local = 1,
};

// =========================================================================
//  GPUParticleData — per-particle state in the ping-pong VBO
//
//  Layout is shared between CPU init and GPU Transform Feedback output.
//  Must match the vertex attribute layout in the update/render shaders.
//
//  Attribute binding:
//    location 0 → posLife      (vec4: xyz=position, w=remaining life)
//    location 1 → velMaxLife   (vec4: xyz=velocity,  w=max life)
//    location 2 → color        (vec4: rgba)
//    location 3 → sizeRotSeed  (vec4: x=size, y=rotation, z=seed, w=unused)
// =========================================================================

struct alignas(16) GPUParticleData {
    Vec3  position;  // offset 0
    float life;      // offset 12  (remaining life; ≤0 → dead / will respawn)

    Vec3  velocity;  // offset 16
    float maxLife;   // offset 28

    Vec4  color;     // offset 32

    float size;      // offset 48
    float rotation;  // offset 52
    float seed;      // offset 56  (per-particle random seed, constant)
    float _pad;      // offset 60
};

static_assert(sizeof(GPUParticleData) == 64, "GPUParticleData must be 64 bytes");
static_assert(alignof(GPUParticleData) == 16, "GPUParticleData must be 16-byte aligned");

// =========================================================================
//  ParticleEmitterData — uploaded to ParticleData UBO (binding 4)
//
//  std140 layout (must match the GLSL uniform block in the update shader):
//    offset   0: vec3  emitterPos  + float deltaTime
//    offset  16: float lifeMin, lifeMax, spreadAngle + uint emitterShape
//    offset  32: vec3  force       + float velocityMin
//    offset  48: vec3  emitterSize + float velocityMax
//    offset  64: vec4  colorStart
//    offset  80: vec4  colorEnd
//    offset  96: float sizeStart, sizeEnd, time + uint useParamTex
//    offset 112: float damping, emissionRate, emissionAccum + uint flags
//  offset 128: vec3  prevEmitterPos + uint burstCount
//  offset 144: uint  maxParticles
//  Total: 160 bytes (padded to 16-byte alignment)
// =========================================================================

struct alignas(16) ParticleEmitterData {
    Vec3     emitterPos;     // offset 0
    float    deltaTime;      // offset 12

    float    lifeMin;        // offset 16
    float    lifeMax;        // offset 20
    float    spreadAngle;    // offset 24  (cone half-angle in degrees)
    uint32_t emitterShape;   // offset 28  (EmitterShape enum)

    Vec3     force;          // offset 32
    float    velocityMin;    // offset 44

    Vec3     emitterSize;    // offset 48  (sphere radius / box half-extents / cone dims)
    float    velocityMax;    // offset 60

    Vec4     colorStart;     // offset 64
    Vec4     colorEnd;       // offset 80

    float    sizeStart;      // offset 96
    float    sizeEnd;        // offset 100
    float    time;           // offset 104  (app-relative, for rand seed)
    uint32_t useParamTex;    // offset 108  (1 = sample curve/gradient textures)

    float    damping;        // offset 112  (velocity damping: vel *= (1-damp*dt))
    float    emissionRate;   // offset 116  (particles per second; 0 = respawn all)
    float    emissionAccum;  // offset 120  (fractional particle accumulator)
    uint32_t flags;          // offset 124  (bit0=paused, bit1=simSpace, bit2=burst)

    Vec3     prevEmitterPos; // offset 128  (previous frame emitter pos, for local space)
    uint32_t burstCount;     // offset 140  (remaining burst particles to spawn)
    uint32_t maxParticles;   // offset 144  (total particle slot count, for emission rate calc)
};

static_assert(offsetof(ParticleEmitterData, emitterPos)   == 0,   "emitterPos offset mismatch");
static_assert(offsetof(ParticleEmitterData, deltaTime)   == 12,  "deltaTime offset mismatch");
static_assert(offsetof(ParticleEmitterData, lifeMin)      == 16,  "lifeMin offset mismatch");
static_assert(offsetof(ParticleEmitterData, lifeMax)      == 20,  "lifeMax offset mismatch");
static_assert(offsetof(ParticleEmitterData, spreadAngle)  == 24,  "spreadAngle offset mismatch");
static_assert(offsetof(ParticleEmitterData, emitterShape) == 28,  "emitterShape offset mismatch");
static_assert(offsetof(ParticleEmitterData, force)        == 32,  "force offset mismatch");
static_assert(offsetof(ParticleEmitterData, velocityMin)  == 44,  "velocityMin offset mismatch");
static_assert(offsetof(ParticleEmitterData, emitterSize)  == 48,  "emitterSize offset mismatch");
static_assert(offsetof(ParticleEmitterData, velocityMax)  == 60,  "velocityMax offset mismatch");
static_assert(offsetof(ParticleEmitterData, colorStart)   == 64,  "colorStart offset mismatch");
static_assert(offsetof(ParticleEmitterData, colorEnd)     == 80,  "colorEnd offset mismatch");
static_assert(offsetof(ParticleEmitterData, sizeStart)    == 96,  "sizeStart offset mismatch");
static_assert(offsetof(ParticleEmitterData, sizeEnd)      == 100, "sizeEnd offset mismatch");
static_assert(offsetof(ParticleEmitterData, time)         == 104, "time offset mismatch");
static_assert(offsetof(ParticleEmitterData, useParamTex)  == 108, "useParamTex offset mismatch");
static_assert(offsetof(ParticleEmitterData, damping)       == 112, "damping offset mismatch");
static_assert(offsetof(ParticleEmitterData, emissionRate)  == 116, "emissionRate offset mismatch");
static_assert(offsetof(ParticleEmitterData, emissionAccum) == 120, "emissionAccum offset mismatch");
static_assert(offsetof(ParticleEmitterData, flags)         == 124, "flags offset mismatch");
static_assert(offsetof(ParticleEmitterData, prevEmitterPos)== 128, "prevEmitterPos offset mismatch");
static_assert(offsetof(ParticleEmitterData, burstCount)    == 140, "burstCount offset mismatch");
static_assert(offsetof(ParticleEmitterData, maxParticles)  == 144, "maxParticles offset mismatch");
static_assert(sizeof(ParticleEmitterData) == 160, "ParticleEmitterData std140 layout mismatch");
static_assert(sizeof(ParticleEmitterData) <= 16384, "ParticleEmitterData exceeds 16KB UBO limit");

inline ParticleEmitterData DefaultParticleEmitterData() {
    ParticleEmitterData d{};
    d.emitterPos     = Vec3(0.0f);
    d.deltaTime      = 0.0f;
    d.lifeMin        = 1.0f;
    d.lifeMax        = 3.0f;
    d.spreadAngle    = 15.0f;
    d.emitterShape   = static_cast<uint32_t>(EmitterShape::Point);
    d.force          = Vec3(0.0f, -9.8f, 0.0f);
    d.velocityMin    = 2.0f;
    d.emitterSize    = Vec3(1.0f);
    d.velocityMax    = 5.0f;
    d.colorStart     = Vec4(1.0f, 0.8f, 0.2f, 1.0f);
    d.colorEnd       = Vec4(1.0f, 0.2f, 0.1f, 0.0f);
    d.sizeStart      = 0.3f;
    d.sizeEnd        = 0.1f;
    d.time           = 0.0f;
    d.useParamTex    = 0;
    d.damping        = 0.0f;
    d.emissionRate   = 0.0f;
    d.emissionAccum  = 0.0f;
    d.flags          = 0;
    d.prevEmitterPos = Vec3(0.0f);
    d.burstCount     = 0;
    d.maxParticles   = 0;
    return d;
}

// =========================================================================
//  ParticleParamCurve — CPU-side 1D float curve, baked to R8 texture
// =========================================================================

struct ParticleParamCurve {
    std::vector<float> keys;    // time points [0, 1]
    std::vector<float> values;  // corresponding values

    float sample(float t) const {
        if (keys.empty()) return 0.0f;
        if (keys.size() == 1) return values[0];
        t = glm::clamp(t, 0.0f, 1.0f);
        for (size_t i = 0; i + 1 < keys.size(); ++i) {
            if (t <= keys[i + 1]) {
                float localT = (t - keys[i]) / (keys[i + 1] - keys[i]);
                return glm::mix(values[i], values[i + 1], localT);
            }
        }
        return values.back();
    }

    static ParticleParamCurve Linear(float start, float end) {
        ParticleParamCurve c;
        c.keys   = {0.0f, 1.0f};
        c.values = {start, end};
        return c;
    }

    static ParticleParamCurve Constant(float value) {
        ParticleParamCurve c;
        c.keys   = {0.0f, 1.0f};
        c.values = {value, value};
        return c;
    }
};

// =========================================================================
//  ParticleParamGradient — CPU-side color gradient, baked to RGBA8 texture
// =========================================================================

struct ParticleParamGradient {
    std::vector<float> keys;    // time points [0, 1]
    std::vector<Vec4>  colors;  // corresponding RGBA colors

    Vec4 sample(float t) const {
        if (keys.empty()) return Vec4(1.0f);
        if (keys.size() == 1) return colors[0];
        t = glm::clamp(t, 0.0f, 1.0f);
        for (size_t i = 0; i + 1 < keys.size(); ++i) {
            if (t <= keys[i + 1]) {
                float localT = (t - keys[i]) / (keys[i + 1] - keys[i]);
                return glm::mix(colors[i], colors[i + 1], localT);
            }
        }
        return colors.back();
    }

    static ParticleParamGradient Linear(const Vec4& start, const Vec4& end) {
        ParticleParamGradient g;
        g.keys   = {0.0f, 1.0f};
        g.colors = {start, end};
        return g;
    }
};

} // namespace spt3d
