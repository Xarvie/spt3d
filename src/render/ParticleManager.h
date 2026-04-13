#pragma once

#include "../Handle.h"
#include "GPUParticleSystem.h"

#include <cstdint>
#include <memory>

namespace spt3d {

class GPUDevice;

struct ParticleEmitterTag {};

using EmitterHandle = detail::HandleT<ParticleEmitterTag>;
inline constexpr EmitterHandle kNullEmitter{};

class ParticleManager {
public:
    ParticleManager();
    ~ParticleManager();

    ParticleManager(const ParticleManager&) = delete;
    ParticleManager& operator=(const ParticleManager&) = delete;

    bool init(GPUDevice* gpu);
    void shutdown();
    bool isValid() const { return m_valid; }

    EmitterHandle createEmitter(const GPUParticleSystem::Config& config);
    void destroyEmitter(EmitterHandle h);
    GPUParticleSystem* getEmitter(EmitterHandle h);

    void update(float deltaTime);
    void render(const Mat4& view);

private:
    GPUDevice* m_gpu = nullptr;
    bool m_valid = false;
    SlotMap<std::unique_ptr<GPUParticleSystem>> m_emitters;
    HandleAllocator<ParticleEmitterTag> m_alloc;
    float m_time = 0.0f;
};

} // namespace spt3d
