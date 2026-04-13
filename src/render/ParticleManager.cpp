#include "ParticleManager.h"
#include "GPUDevice.h"

namespace spt3d {

ParticleManager::ParticleManager() = default;
ParticleManager::~ParticleManager() { shutdown(); }

bool ParticleManager::init(GPUDevice* gpu) {
    if (!gpu) return false;
    m_gpu = gpu;
    m_valid = true;
    return true;
}

void ParticleManager::shutdown() {
    if (!m_valid) return;
    m_emitters.forEach([](std::unique_ptr<GPUParticleSystem>& sys) {
        if (sys) sys->shutdown();
    });
    m_emitters = SlotMap<std::unique_ptr<GPUParticleSystem>>();
    m_alloc.reset();
    m_valid = false;
    m_gpu = nullptr;
}

EmitterHandle ParticleManager::createEmitter(const GPUParticleSystem::Config& config) {
    if (!m_valid || !m_gpu) return kNullEmitter;

    auto sys = std::make_unique<GPUParticleSystem>();
    if (!sys->init(m_gpu, config)) return kNullEmitter;

    EmitterHandle h = m_alloc.allocate();
    if (!m_emitters.insertAt(h.value, std::move(sys))) {
        sys->shutdown();
        return kNullEmitter;
    }
    return h;
}

void ParticleManager::destroyEmitter(EmitterHandle h) {
    if (!h.Valid()) return;
    auto* sys = m_emitters.get(h.value);
    if (sys && *sys) {
        (*sys)->shutdown();
    }
    uint8_t newGen = m_emitters.remove(h.value);
    if (newGen) m_alloc.recycle(h.Index(), newGen);
}

GPUParticleSystem* ParticleManager::getEmitter(EmitterHandle h) {
    if (!h.Valid()) return nullptr;
    auto* sys = m_emitters.get(h.value);
    return sys ? sys->get() : nullptr;
}

void ParticleManager::update(float deltaTime) {
    if (!m_valid) return;
    m_time += deltaTime;
    m_emitters.forEach([deltaTime, this](std::unique_ptr<GPUParticleSystem>& sys) {
        if (sys && sys->isValid()) {
            sys->setTime(m_time);
            sys->update(deltaTime);
        }
    });
}

void ParticleManager::render(const Mat4& view) {
    if (!m_valid) return;
    m_emitters.forEach([&view](std::unique_ptr<GPUParticleSystem>& sys) {
        if (sys && sys->isValid()) {
            sys->render(view);
        }
    });
}

} // namespace spt3d
