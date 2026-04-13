#pragma once
#include <memory>
#include <functional>

#include "platform/Platform.h"
#include "resource/ResourceSystem.h"
#include "render/Skybox.h"
#include "render/ParticleManager.h"

namespace spt3d {

class AppConfig;
class GPUDevice;
class Renderer;

class Engine {
public:
    static Engine& get();

    bool init(const AppConfig& cfg);
    void shutdown();
    bool isRunning() const;

    IPlatformHub&   platform();
    GPUDevice&      gpu();
    Renderer&       renderer();
    ResourceSystem& resources();
    Skybox&         skybox();
    ParticleManager& particles();

    void run(std::function<void(float)> tick, int targetFps = 0);
    void beginFrame();
    void endFrame();
    bool shouldQuit() const;
    void quit();

private:
    Engine() = default;
    ~Engine() = default;
    Engine(const Engine&) = delete;
    void operator=(const Engine&) = delete;

    struct Impl {
        std::unique_ptr<IPlatformHub> platform;
        GPUDevice*  gpu      = nullptr;
        Renderer*   renderer = nullptr;
        ResourceSystem resourceSystem;
        std::unique_ptr<Skybox> skybox;
        std::unique_ptr<ParticleManager> particles;
        std::function<void(float)> tickFn;
        bool running = false;
    };
    std::unique_ptr<Impl> impl;

    void internalTick(float dt);
};

inline Engine& Engine::get() {
    static Engine s_instance;
    return s_instance;
}

inline bool Engine::init(const AppConfig& cfg) {
    if (impl) return true;
    impl = std::make_unique<Impl>();

    auto plat = createPlatform();
    if (!plat) return false;

    PlatformConfig pcfg;
    pcfg.width     = cfg.width;
    pcfg.height    = cfg.height;
    pcfg.title     = std::string(cfg.title);
    pcfg.highDpi   = cfg.highDpi;
    pcfg.resizable = cfg.resizable;
    pcfg.vsync     = cfg.vsync;
    pcfg.targetFps = cfg.targetFps;
    pcfg.canvasId  = std::string(cfg.canvas);

    if (!plat->initialize(pcfg)) return false;
    impl->platform = std::move(plat);

    impl->gpu = new GPUDevice();
    if (!impl->gpu->init()) { shutdown(); return false; }

    impl->renderer = new Renderer();
    RendererConfig rcfg;
    rcfg.defaultClearColor = cfg.clearColor;
    if (!impl->renderer->init(impl->gpu, rcfg)) { shutdown(); return false; }

    impl->skybox = std::make_unique<Skybox>();
    if (!impl->skybox->init(impl->gpu)) { shutdown(); return false; }
    impl->renderer->setSkybox(impl->skybox.get());

    impl->particles = std::make_unique<ParticleManager>();
    if (!impl->particles->init(impl->gpu)) { shutdown(); return false; }
    impl->renderer->setParticleManager(impl->particles.get());

    resources().init();

    impl->running = true;
    return true;
}

inline void Engine::shutdown() {
    if (!impl) return;
    impl->running = false;
    resources().shutdown();
    if (impl->particles) { impl->particles->shutdown(); impl->particles.reset(); }
    if (impl->skybox) { impl->skybox->shutdown(); impl->skybox.reset(); }
    if (impl->renderer) { impl->renderer->setParticleManager(nullptr); impl->renderer->setSkybox(nullptr); delete impl->renderer; impl->renderer = nullptr; }
    if (impl->gpu)     { impl->gpu->shutdown(); delete impl->gpu; impl->gpu = nullptr; }
    if (impl->platform) { impl->platform->shutdown(); impl->platform.reset(); }
    impl.reset();
}

inline bool Engine::isRunning() const { return impl && impl->running; }

inline IPlatformHub&   Engine::platform()  { return *impl->platform; }
inline GPUDevice&      Engine::gpu()       { return *impl->gpu; }
inline Renderer&       Engine::renderer()  { return *impl->renderer; }
inline ResourceSystem& Engine::resources() { return impl->resourceSystem; }
inline Skybox&         Engine::skybox()    { return *impl->skybox; }
inline ParticleManager& Engine::particles() { return *impl->particles; }

inline void Engine::run(std::function<void(float)> tick, int targetFps) {
    impl->tickFn = std::move(tick);
    if (targetFps > 0 && impl->platform) {
        impl->platform->setTargetFps(std::clamp(targetFps, 1, 60));
    }
    if (impl->platform && impl->running) {
        impl->platform->runMainLoop([this](float dt) { internalTick(dt); });
    }
}

inline void Engine::internalTick(float dt) {
    if (!impl->running) {
        if (impl->platform) impl->platform->exitApplication();
        return;
    }
    if (impl->renderer && impl->platform) {
        auto wi = impl->platform->getWindowSystem()->getWindowInfo();
        impl->renderer->beginFrame(wi.screenWidth, wi.screenHeight);
    }
    if (impl->tickFn) impl->tickFn(dt);
    if (impl->particles) impl->particles->update(dt);
    if (impl->renderer) impl->renderer->endFrame();
}

inline void Engine::beginFrame() {
    if (impl->renderer && impl->platform) {
        auto wi = impl->platform->getWindowSystem()->getWindowInfo();
        impl->renderer->beginFrame(wi.screenWidth, wi.screenHeight);
    }
}

inline void Engine::endFrame() {
    if (impl->renderer) impl->renderer->endFrame();
}

inline bool Engine::shouldQuit() const { return !impl->running; }

inline void Engine::quit() { impl->running = false; }

} // namespace spt3d
