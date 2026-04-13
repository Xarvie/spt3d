#include "Spt3D.h"
#include "resource/ResourceSystem.h"
#include "render/Renderer.h"
#include "render/GPUDevice.h"
#include "render/ShaderAssembler.h"
#include "render/VariantKey.h"
#include "render/VertexLayout.h"
#include "render/DrawItem.h"
#include "render/Skybox.h"
#include "platform/Platform.h"
#include "Engine.h"
#include "animation/AnimationInstance.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstring>
#include <iostream>
#include <unordered_set>
#include <string>
#include <vector>

namespace spt3d {

// =========================================================================
//  Internal state
// =========================================================================

static AppConfig          g_config;
static bool               g_running        = false;
static double             g_time           = 0.0;
static float              g_delta          = 0.0f;
static int                g_fps            = 0;

// Input state
static std::unordered_set<std::string> g_keysDown;
static float                 g_mouseDX = 0.0f;
static float                 g_mouseDY = 0.0f;
static float                 g_mouseX  = 0.0f;
static float                 g_mouseY  = 0.0f;
static float                 g_wheelDX = 0.0f;
static float                 g_wheelDY = 0.0f;
static bool                  g_mouseButtons[3] = {false, false, false};

// Input snapshots (consumed by Get* functions, reset each BeginFrame)
static float s_snapMouseDX = 0.0f;
static float s_snapMouseDY = 0.0f;
static float s_snapWheelDX = 0.0f;
static float s_snapWheelDY = 0.0f;

static constexpr int kMaxTouches = 10;
static TouchState             g_touches[kMaxTouches];
static int                    g_touchCount = 0;
static int                    s_activeTouchIndices[kMaxTouches];

static auto s_lastFrameTime = std::chrono::steady_clock::now();

// =========================================================================
//  Resource Manager
// =========================================================================

ResourceSystem& GetResourceSystem() {
    return Engine::get().resources();
}

ResPtr<MeshData> AcquireMesh(std::string_view path, std::function<void(const LoadResult<MeshData>&)> cb) {
    return Engine::get().resources().acquire<MeshData>(std::string(path), cb);
}

ResPtr<SkeletonData> AcquireSkeleton(std::string_view path, std::function<void(const LoadResult<SkeletonData>&)> cb) {
    return Engine::get().resources().acquire<SkeletonData>(std::string(path), cb);
}

ResPtr<AnimationData> AcquireAnimation(std::string_view path, std::function<void(const LoadResult<AnimationData>&)> cb) {
    return Engine::get().resources().acquire<AnimationData>(std::string(path), cb);
}

ResPtr<TextureData> AcquireTexture(std::string_view path, std::function<void(const LoadResult<TextureData>&)> cb) {
    return Engine::get().resources().acquire<TextureData>(std::string(path), cb);
}

void ProcessResources() {
    VirtualFileSystem::Instance().processCompleted();
    Engine::get().resources().update();
}

void LoadMesh(std::string_view path, std::function<void(MeshHandle)> cb) {
    AcquireMesh(path, [cb](const LoadResult<MeshData>& result) {
        if (result.success && result.data) {
            MeshHandle h = CreateMesh(*result.data);
            if (cb) cb(h);
        } else {
            if (cb) cb(kNullMesh);
        }
    });
}

void LoadSkeleton(std::string_view path, std::function<void(std::shared_ptr<SkeletonData>)> cb) {
    AcquireSkeleton(path, [cb](const LoadResult<SkeletonData>& result) {
        if (result.success && result.data) {
            if (cb) cb(result.data);
        } else {
            if (cb) cb(nullptr);
        }
    });
}

void LoadAnimation(std::string_view path, std::function<void(std::shared_ptr<AnimationData>)> cb) {
    AcquireAnimation(path, [cb](const LoadResult<AnimationData>& result) {
        if (result.success && result.data) {
            if (cb) cb(result.data);
        } else {
            if (cb) cb(nullptr);
        }
    });
}

void LoadTexture(std::string_view path, std::function<void(TexHandle)> cb) {
    AcquireTexture(path, [cb](const LoadResult<TextureData>& result) {
        if (result.success && result.data) {
            TexHandle h = CreateTexture(*result.data);
            if (cb) cb(h);
        } else {
            if (cb) cb(kNullTex);
        }
    });
}

// =========================================================================
//  Lifecycle
// =========================================================================

bool Init(const AppConfig& cfg) {
    std::cout << "[Spt3D] Init() start..." << std::endl;
    g_config = cfg;

    std::cout << "[Spt3D] Init via Engine..." << std::endl;
    if (!Engine::get().init(cfg)) {
        std::cerr << "[Spt3D] Engine init failed" << std::endl;
        return false;
    }
    std::cout << "[Spt3D] All subsystems initialized via Engine" << std::endl;

    // Bridge platform events to public Signals
    Engine::get().platform().getWindowSystem()->onWindowResizeConnect(
        [](int w, int h) { OnResize().emit(w, h); });
    Engine::get().platform().onAppShowConnect(
        []() { OnFocusGain().emit(); });
    Engine::get().platform().onAppHideConnect(
        []() { OnFocusLost().emit(); });

    auto* input = Engine::get().platform().getInputSystem();
    if (input) {
        input->onKeyConnect([](const KeyEvent& e) {
            if (e.type == KeyEvent::Down) g_keysDown.insert(e.key);
            else if (e.type == KeyEvent::Up) g_keysDown.erase(e.key);
        });
        input->onMouseConnect([](const MouseEvent& e) {
            if (e.type == MouseEvent::Move) {
                g_mouseDX += e.deltaX;
                g_mouseDY += e.deltaY;
                g_mouseX = e.x;
                g_mouseY = e.y;
            } else if (e.type == MouseEvent::Down) {
                if (e.button >= 0 && e.button < 3) g_mouseButtons[e.button] = true;
            } else if (e.type == MouseEvent::Up) {
                if (e.button >= 0 && e.button < 3) g_mouseButtons[e.button] = false;
            } else if (e.type == MouseEvent::Wheel) {
                g_wheelDX += e.deltaX;
                g_wheelDY += e.deltaY;
            }
        });
        input->onTouchConnect([](const TouchEvent& e) {
            if (e.type == TouchEvent::Begin || e.type == TouchEvent::Move) {
                int slot = -1;
                for (int i = 0; i < kMaxTouches; ++i) {
                    if (g_touches[i].id == e.id) { slot = i; break; }
                }
                if (slot < 0 && e.type == TouchEvent::Begin) {
                    for (int i = 0; i < kMaxTouches; ++i) {
                        if (!g_touches[i].active) { slot = i; break; }
                    }
                }
                if (slot >= 0) {
                    g_touches[slot].id = e.id;
                    g_touches[slot].x = e.x;
                    g_touches[slot].y = e.y;
                    g_touches[slot].active = true;
                }
            } else if (e.type == TouchEvent::End || e.type == TouchEvent::Cancel) {
                for (int i = 0; i < kMaxTouches; ++i) {
                    if (g_touches[i].id == e.id) {
                        g_touches[i].active = false;
                        g_touches[i].id = -1;
                        break;
                    }
                }
            }
            g_touchCount = 0;
            for (int i = 0; i < kMaxTouches; ++i)
                if (g_touches[i].active) g_touchCount++;
        });
    }

    g_running    = true;
    g_time       = 0.0;
    g_delta      = 0.0f;
    g_fps        = 0;
    s_lastFrameTime = std::chrono::steady_clock::now();

    std::cout << "[Spt3D] Initialized successfully" << std::endl;
    return true;
}

// Common input snapshot logic used by both Run() and BeginFrame()
static void SnapshotInput() {
    s_snapMouseDX = g_mouseDX; g_mouseDX = 0.0f;
    s_snapMouseDY = g_mouseDY; g_mouseDY = 0.0f;
    s_snapWheelDX = g_wheelDX; g_wheelDX = 0.0f;
    s_snapWheelDY = g_wheelDY; g_wheelDY = 0.0f;

    int ai = 0;
    for (int i = 0; i < kMaxTouches && ai < g_touchCount; ++i)
        if (g_touches[i].active) s_activeTouchIndices[ai++] = i;
}

void Run(std::function<void()> tick, int targetFps) {
    Engine::get().run([tick](float) {
        auto now = std::chrono::steady_clock::now();
        g_delta = std::chrono::duration<float>(now - s_lastFrameTime).count();
        s_lastFrameTime = now;
        g_time += g_delta;

        SnapshotInput();
        tick();
    }, targetFps);
}

void Run(std::function<void(float)> tick, int targetFps) {
    Engine::get().run([tick](float) {
        auto now = std::chrono::steady_clock::now();
        g_delta = std::chrono::duration<float>(now - s_lastFrameTime).count();
        s_lastFrameTime = now;
        g_time += g_delta;

        SnapshotInput();
        tick(g_delta);
    }, targetFps);
}

void SetTargetFps(int fps) {
    if (Engine::get().isRunning() && fps > 0) Engine::get().platform().setTargetFps(std::clamp(fps, 1, 60));
}

void Shutdown() {
    Engine::get().quit();
    Engine::get().shutdown();

    // Reset timing state so a subsequent Init() starts clean
    g_time       = 0.0;
    g_delta      = 0.0f;
    g_fps        = 0;

    std::cout << "[Spt3D] Shutdown complete" << std::endl;
}

void Quit() {
    Engine::get().quit();
}

bool ShouldQuit() {
    return Engine::get().shouldQuit();
}

// =========================================================================
//  Window
// =========================================================================

int ScreenW() {
    return Engine::get().isRunning() ? Engine::get().platform().getWindowSystem()->getWindowInfo().screenWidth : 0;
}

int ScreenH() {
    return Engine::get().isRunning() ? Engine::get().platform().getWindowSystem()->getWindowInfo().screenHeight : 0;
}

int RenderW() {
    return Engine::get().isRunning() ? Engine::get().platform().getWindowSystem()->getWindowInfo().renderWidth : 0;
}

int RenderH() {
    return Engine::get().isRunning() ? Engine::get().platform().getWindowSystem()->getWindowInfo().renderHeight : 0;
}

float DPR() {
    return Engine::get().isRunning() ? Engine::get().platform().getWindowSystem()->getWindowInfo().pixelRatio : 1.0f;
}

bool Focused() {
    return Engine::get().isRunning() ? Engine::get().platform().getWindowSystem()->getWindowInfo().focused : false;
}

bool IsFullscreen() {
    static bool warned = false;
    if (!warned) { std::cout << "[Spt3D][WARN] IsFullscreen() not yet implemented\n"; warned = true; }
    return false;
}

void ToggleFullscreen() {
    std::cout << "[Spt3D][WARN] ToggleFullscreen() not yet implemented\n";
}

// =========================================================================
//  Timing
// =========================================================================

float Delta() { return g_delta; }
double Time() { return g_time; }
int FPS() { return g_fps; }

// =========================================================================
//  Platform events
// =========================================================================

Signal<int, int>& OnResize() {
    static Signal<int, int> sig;
    return sig;
}

Signal<>& OnFocusGain() {
    static Signal<> sig;
    return sig;
}

Signal<>& OnFocusLost() {
    static Signal<> sig;
    return sig;
}

Signal<>& OnQuit() {
    static Signal<> sig;
    return sig;
}

Signal<std::string_view>& OnDropFile() {
    static Signal<std::string_view> sig;
    return sig;
}

// =========================================================================
//  GPU Resources
// =========================================================================

MeshHandle CreateMesh(const MeshData& data) {
    return Engine::get().isRunning() ? Engine::get().gpu().createMesh(data) : MeshHandle{};
}

MeshHandle CreateDynamicMesh(const VertexLayout& layout, uint32_t maxVerts,
                              uint32_t maxIdx, bool use32bit) {
    return Engine::get().isRunning()
        ? Engine::get().gpu().createDynamicMesh(layout, maxVerts, maxIdx, use32bit)
        : MeshHandle{};
}

void DestroyMesh(MeshHandle mesh) {
    if (Engine::get().isRunning()) Engine::get().gpu().destroyMesh(mesh);
}

TexHandle CreateTexture(const TextureData& data) {
    return Engine::get().isRunning() ? Engine::get().gpu().createTexture(data) : TexHandle{};
}

TexHandle CreateTexture(const TexDesc& desc) {
    return Engine::get().isRunning() ? Engine::get().gpu().createTexture(desc) : TexHandle{};
}

TexHandle CreateTexture(int w, int h, Fmt fmt, const void* pixels) {
    TexDesc desc;
    desc.width = w; desc.height = h; desc.format = fmt;
    desc.pixels = pixels;
    return CreateTexture(desc);
}

void DestroyTexture(TexHandle tex) {
    if (Engine::get().isRunning()) Engine::get().gpu().destroyTexture(tex);
}

RTHandle CreateRT(int w, int h, Fmt colorFmt, Fmt depthFmt) {
    RTDesc d;
    d.width = w; d.height = h; d.colorFmt = colorFmt; d.depthFmt = depthFmt;
    return Engine::get().isRunning() ? Engine::get().gpu().createRT(d) : RTHandle{};
}

RTHandle CreateRT(const RTDesc& desc) {
    return Engine::get().isRunning() ? Engine::get().gpu().createRT(desc) : RTHandle{};
}

void DestroyRT(RTHandle rt) {
    if (Engine::get().isRunning()) Engine::get().gpu().destroyRT(rt);
}

ShaderHandle CreateShader(const ShaderDesc& desc) {
    return Engine::get().isRunning() ? Engine::get().gpu().createShader(desc) : ShaderHandle{};
}

void DestroyShader(ShaderHandle h) {
    if (Engine::get().isRunning()) Engine::get().gpu().destroyShader(h);
}

TexHandle GetRTColorTexture(RTHandle rt) {
    return Engine::get().isRunning() ? Engine::get().gpu().getRTColorTexture(rt) : TexHandle{};
}

TexHandle GetWhiteTexture() {
    return Engine::get().isRunning() ? Engine::get().gpu().getWhiteTexture() : TexHandle{};
}

ShaderHandle AssembleShader(const VariantKey& key) {
    return Engine::get().isRunning()
        ? ShaderAssembler::assemble(&Engine::get().gpu(), key)
        : ShaderHandle{};
}

bool IsKeyDown(const std::string& key) {
    return g_keysDown.count(key) > 0;
}

void GetMouseDelta(float& dx, float& dy) {
    dx = s_snapMouseDX;
    dy = s_snapMouseDY;
}

void SetMouseLock(bool locked) {
    if (Engine::get().isRunning()) {
        auto* win = Engine::get().platform().getWindowSystem();
        if (win) win->setMouseLock(locked);
    }
}

int GetTouchCount() { return g_touchCount; }

const TouchState& GetTouch(int index) {
    static TouchState s_invalid;
    if (index < 0 || index >= g_touchCount) return s_invalid;
    return g_touches[s_activeTouchIndices[index]];
}

bool IsMouseDown(int button) {
    if (button >= 0 && button < 3) return g_mouseButtons[button];
    return false;
}

void GetMousePos(float& x, float& y) {
    x = g_mouseX;
    y = g_mouseY;
}

void GetMouseWheel(float& dx, float& dy) {
    dx = s_snapWheelDX;
    dy = s_snapWheelDY;
}

// =========================================================================
//  Instanced skinned rendering
// =========================================================================
//  Material
// =========================================================================

Material CreateMaterial(ShaderHandle shader) {
    Material mat;
    mat.shader = shader;
    return mat;
}

Material CreatePBRMaterial(TexHandle albedo) {
    auto& gpu = Engine::get().gpu();
    ShaderHandle shader = ShaderAssembler::assemble(&gpu, VariantPresets::OpaqueLit);
    TexHandle tex = albedo.Valid() ? albedo : gpu.getWhiteTexture();
    return Material::DefaultPBR(shader, tex);
}

Material CreateSkinnedMaterial(TexHandle albedo) {
    auto& gpu = Engine::get().gpu();
    ShaderHandle shader = ShaderAssembler::assemble(&gpu, VariantPresets::SkinnedLit);
    TexHandle tex = albedo.Valid() ? albedo : gpu.getWhiteTexture();
    return Material::DefaultSkinned(shader, tex);
}

Material CreateSkinnedNormalMaterial(TexHandle albedo, TexHandle normalMap) {
    auto& gpu = Engine::get().gpu();
    ShaderHandle shader = ShaderAssembler::assemble(&gpu, VariantPresets::SkinnedLitNormal);
    TexHandle alb = albedo.Valid() ? albedo : gpu.getWhiteTexture();
    TexHandle nrm = normalMap.Valid() ? normalMap : gpu.getNormalTexture();
    return Material::DefaultSkinned(shader, alb, nrm);
}

Material CreateInstancedSkinnedMaterial(TexHandle albedo) {
    auto& gpu = Engine::get().gpu();
    ShaderHandle shader = ShaderAssembler::assemble(&gpu, VariantPresets::SkinnedInstancedLit);
    TexHandle tex = albedo.Valid() ? albedo : gpu.getWhiteTexture();
    return Material::DefaultInstancedMesh(shader, tex);
}

Material CreateInstancedSkinnedNormalMaterial(TexHandle albedo, TexHandle normalMap) {
    auto& gpu = Engine::get().gpu();
    ShaderHandle shader = ShaderAssembler::assemble(&gpu, VariantPresets::SkinnedInstancedLitNormal);
    TexHandle alb = albedo.Valid() ? albedo : gpu.getWhiteTexture();
    TexHandle nrm = normalMap.Valid() ? normalMap : gpu.getNormalTexture();
    return Material::DefaultInstancedMesh(shader, alb, nrm);
}

Material CreateStaticInstancedMaterial(TexHandle albedo) {
    auto& gpu = Engine::get().gpu();
    ShaderHandle shader = ShaderAssembler::assemble(&gpu, VariantPresets::StaticInstancedLit);
    TexHandle tex = albedo.Valid() ? albedo : gpu.getWhiteTexture();
    Material m;
    m.shader = shader;
    Material::applyOpaqueState(m);
    Material::applyBlinnPhongDefaults(m);
    m.data.alphaCutoff = 0.0f;
    m.textures[0] = tex;
    return m;
}

Material CreateSpriteMaterial(TexHandle texture) {
    auto& gpu = Engine::get().gpu();
    ShaderHandle shader = ShaderAssembler::assemble(&gpu, VariantPresets::Sprite);
    TexHandle tex = texture.Valid() ? texture : gpu.getWhiteTexture();
    return Material::DefaultSprite(shader, tex);
}

Material CreateFlatColorMaterial() {
    ShaderHandle shader = ShaderAssembler::assemble(&Engine::get().gpu(), VariantPresets::FlatColorVariant);
    return Material::DefaultFlatColor(shader);
}

MaterialHandle StoreMaterial(const Material& mat) {
    assert(Engine::get().isRunning());
    return Engine::get().renderer().createMaterial(mat);
}

const Material* GetMaterial(MaterialHandle h) {
    assert(Engine::get().isRunning());
    return Engine::get().renderer().getMaterial(h);
}

void UpdateMaterial(MaterialHandle h, const Material& mat) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().updateMaterial(h, mat);
}

void DestroyMaterial(MaterialHandle h) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().destroyMaterial(h);
}

void SetMaterialTexture(MaterialHandle h, uint8_t unit, TexHandle tex) {
    assert(Engine::get().isRunning());
    if (auto* mat = Engine::get().renderer().getMaterial(h))
        mat->setTexture(unit, tex);
}

void SetMaterialBaseColor(MaterialHandle h, const Vec4& color) {
    assert(Engine::get().isRunning());
    if (auto* mat = Engine::get().renderer().getMaterial(h))
        mat->data.baseColor = color;
}

void Draw(MeshHandle mesh, MaterialHandle mat, const Mat4& transform) {
    assert(Engine::get().isRunning());
    if (auto* m = Engine::get().renderer().getMaterial(mat))
        Engine::get().renderer().drawMesh(mesh, *m, transform);
}

// =========================================================================
//  Camera
// =========================================================================

void SetCamera(const Camera3D& cam) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().setCamera(cam);
}

void SetCamera(const Camera2D& cam) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().setCamera(cam);
}

Camera3D& GetCamera3D() {
    assert(Engine::get().isRunning() && "GetCamera3D() called before Init()");
    return Engine::get().renderer().camera3D();
}

Camera2D& GetCamera2D() {
    assert(Engine::get().isRunning() && "GetCamera2D() called before Init()");
    return Engine::get().renderer().camera2D();
}

// =========================================================================
//  Pipeline
// =========================================================================

void SetPipeline(const Pipeline& pipeline) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().setPipeline(pipeline);
}

Pipeline& GetPipeline() {
    assert(Engine::get().isRunning() && "GetPipeline() called before Init()");
    return Engine::get().renderer().pipeline();
}

void SetPassCamera(uint8_t passIndex, const Camera3D& cam) {
    assert(Engine::get().isRunning());
    auto& pipe = Engine::get().renderer().pipeline();
    if (passIndex < pipe.passCount())
        pipe.pass(passIndex).setCamera(&cam);
}

void SetPassCamera(uint8_t passIndex, const Camera2D& cam) {
    assert(Engine::get().isRunning());
    auto& pipe = Engine::get().renderer().pipeline();
    if (passIndex < pipe.passCount())
        pipe.pass(passIndex).setCamera(&cam);
}

void Set2DPassIndex(uint8_t passIndex) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().set2DPassIndex(passIndex);
}

uint8_t Get2DPassIndex() {
    return Engine::get().isRunning() ? Engine::get().renderer().get2DPassIndex() : 0;
}

void SetShadowMap(RTHandle shadowRT, const Mat4& lightVP, const Vec3& lightDir) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().setShadowMap(shadowRT, lightVP, lightDir);
}

void SetShadowBias(float constantBias, float normalBias) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().setShadowBias(constantBias, normalBias);
}

void SetLight(const Vec3& color, const Vec3& ambient) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().setLight(color, ambient);
}

// =========================================================================
//  CSM (Cascaded Shadow Maps)
// =========================================================================

void EnableCSM(const CSMConfig& config) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().enableCSM(config);
}

void DisableCSM() {
    assert(Engine::get().isRunning());
    Engine::get().renderer().disableCSM();
}

bool IsCSMEnabled() {
    return Engine::get().isRunning() && Engine::get().renderer().isCSMEnabled();
}

void SetCSMLight(const Vec3& lightDir, const Vec3& color, const Vec3& ambient) {
    assert(Engine::get().isRunning());
    auto& renderer = Engine::get().renderer();

    renderer.setCSMLightColors(color, ambient);
    renderer.setCSMLightDir(lightDir);

    if (auto* csm = renderer.getCSM()) {
        renderer.setShadowBias(csm->config().depthBias, csm->config().normalBias);
    }
}

void SetCSMBias(float depthBias, float normalBias) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().setShadowBias(depthBias, normalBias);
}

RTHandle GetCSMAtlasRT() {
    return Engine::get().isRunning() ? Engine::get().renderer().getCSMAtlasRT() : RTHandle{};
}

const CascadeShadowMap* GetCSM() {
    return Engine::get().isRunning() ? Engine::get().renderer().getCSM() : nullptr;
}

void SetupCSMPipeline(const CSMConfig& config, Color clearColor) {
    assert(Engine::get().isRunning());
    auto& renderer = Engine::get().renderer();

    // Enable CSM (creates atlas RT)
    renderer.enableCSM(config);

    // Build the pipeline using the CSM atlas RT
    RTHandle atlasRT = renderer.getCSMAtlasRT();
    Pipeline pipe = Pipeline::CSMForwardOverlay(atlasRT, clearColor);

    renderer.setPipeline(pipe);
}

// =========================================================================
//  Post-Processing (PostFX)
// =========================================================================

PostFXParams& GetPostFXParams() {
    assert(Engine::get().isRunning());
    return Engine::get().renderer().postfxStack().params();
}

void SetPostFXActive(bool active) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().setPostFXActive(active);
}

bool IsPostFXActive() {
    assert(Engine::get().isRunning());
    return Engine::get().renderer().isPostFXActive();
}

void SetPostFXEnabled(PostFXType type, bool enabled) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().postfxStack().setEnabled(type, enabled);
}

bool IsPostFXEnabled(PostFXType type) {
    assert(Engine::get().isRunning());
    return Engine::get().renderer().postfxStack().isEnabled(type);
}

void EnableBloom(float threshold, float intensity, int iterations) {
    assert(Engine::get().isRunning());
    SetPostFXEnabled(PostFXType::Bloom, true);

    auto& pfx = Engine::get().renderer().postfxStack().params();
    pfx.bloomThreshold  = threshold;
    pfx.bloomIntensity  = intensity;
    pfx.bloomIterations = std::max(iterations, 2);
}

void SetToneMapMode(uint8_t mode) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().postfxStack().params().toneMapMode = mode;
}

void SetExposure(float exposure) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().postfxStack().params().exposure = exposure;
}

void SetBloomParams(float threshold, float intensity, float radius, int iterations) {
    assert(Engine::get().isRunning());
    auto& p = Engine::get().renderer().postfxStack().params();
    p.bloomThreshold  = threshold;
    p.bloomIntensity  = intensity;
    p.bloomRadius     = radius;
    p.bloomIterations = std::max(iterations, 2);
}

void SetVignette(float intensity, float smoothness) {
    assert(Engine::get().isRunning());
    auto& p = Engine::get().renderer().postfxStack().params();
    p.vignetteIntensity  = intensity;
    p.vignetteSmoothness = smoothness;
}

void SetColorAdjust(float brightness, float contrast, float saturation, const Vec3& balance) {
    assert(Engine::get().isRunning());
    auto& p = Engine::get().renderer().postfxStack().params();
    p.brightness   = brightness;
    p.contrast     = contrast;
    p.saturation   = saturation;
    p.colorBalance = balance;
}

void SetFXAAParams(float spanMax, float reduceMin, float reduceMul) {
    assert(Engine::get().isRunning());
    auto& p = Engine::get().renderer().postfxStack().params();
    p.fxaaSpanMax  = spanMax;
    p.fxaaReduceMin = reduceMin;
    p.fxaaReduceMul = reduceMul;
}

void SetFilmGrain(float intensity, float size) {
    assert(Engine::get().isRunning());
    auto& p = Engine::get().renderer().postfxStack().params();
    p.grainIntensity = intensity;
    p.grainSize      = size;
}

// =========================================================================
//  Skybox
// =========================================================================

Skybox& GetSkybox() {
    assert(Engine::get().isRunning());
    return Engine::get().skybox();
}

void SetSkyboxTexture(TexHandle texture) {
    assert(Engine::get().isRunning());
    Engine::get().skybox().setTexture(texture);
}

void SetSkyboxIntensity(float intensity) {
    assert(Engine::get().isRunning());
    Engine::get().skybox().setIntensity(intensity);
}

void SetSkyboxRotation(float radians) {
    assert(Engine::get().isRunning());
    Engine::get().skybox().setRotation(radians);
}

void SetSkyboxEnabled(bool enabled) {
    assert(Engine::get().isRunning());
    Engine::get().skybox().setEnabled(enabled);
}

void SetSkyboxConfig(const SkyboxConfig& config) {
    assert(Engine::get().isRunning());
    Engine::get().skybox().setConfig(config);
}

// =========================================================================
//  GPU Particles
// =========================================================================

EmitterHandle CreateEmitter(const GPUParticleSystem::Config& config) {
    assert(Engine::get().isRunning());
    return Engine::get().particles().createEmitter(config);
}

void DestroyEmitter(EmitterHandle h) {
    assert(Engine::get().isRunning());
    Engine::get().particles().destroyEmitter(h);
}

void SetEmitterParams(EmitterHandle h, const ParticleEmitterData& params) {
    assert(Engine::get().isRunning());
    if (auto* sys = Engine::get().particles().getEmitter(h))
        sys->setEmitterParams(params);
}

void SetEmitterPosition(EmitterHandle h, const Vec3& pos) {
    assert(Engine::get().isRunning());
    if (auto* sys = Engine::get().particles().getEmitter(h))
        sys->setEmitterPosition(pos);
}

void SetEmitterForce(EmitterHandle h, const Vec3& force) {
    assert(Engine::get().isRunning());
    if (auto* sys = Engine::get().particles().getEmitter(h))
        sys->setForce(force);
}

void SetEmitterShape(EmitterHandle h, EmitterShape shape, const Vec3& size) {
    assert(Engine::get().isRunning());
    if (auto* sys = Engine::get().particles().getEmitter(h))
        sys->setEmitterShape(shape, size);
}

void SetEmitterParamCurves(EmitterHandle h,
                            const ParticleParamCurve& sizeCurve,
                            const ParticleParamCurve& velocityCurve) {
    assert(Engine::get().isRunning());
    if (auto* sys = Engine::get().particles().getEmitter(h))
        sys->setParamCurves(sizeCurve, velocityCurve);
}

void SetEmitterColorGradient(EmitterHandle h, const ParticleParamGradient& gradient) {
    assert(Engine::get().isRunning());
    if (auto* sys = Engine::get().particles().getEmitter(h))
        sys->setColorGradient(gradient);
}

void EnableEmitterParamTextures(EmitterHandle h, bool enable) {
    assert(Engine::get().isRunning());
    if (auto* sys = Engine::get().particles().getEmitter(h))
        sys->enableParamTextures(enable);
}

uint32_t GetEmitterMaxParticles(EmitterHandle h) {
    assert(Engine::get().isRunning());
    if (auto* sys = Engine::get().particles().getEmitter(h))
        return sys->getMaxParticles();
    return 0;
}

void SetEmitterDamping(EmitterHandle h, float damping) {
    assert(Engine::get().isRunning());
    if (auto* sys = Engine::get().particles().getEmitter(h))
        sys->setDamping(damping);
}

void SetEmitterEmissionRate(EmitterHandle h, float particlesPerSec) {
    assert(Engine::get().isRunning());
    if (auto* sys = Engine::get().particles().getEmitter(h))
        sys->setEmissionRate(particlesPerSec);
}

void SetEmitterSimulationSpace(EmitterHandle h, SimulationSpace space) {
    assert(Engine::get().isRunning());
    if (auto* sys = Engine::get().particles().getEmitter(h))
        sys->setSimulationSpace(space);
}

void SetEmitterPaused(EmitterHandle h, bool paused) {
    assert(Engine::get().isRunning());
    if (auto* sys = Engine::get().particles().getEmitter(h))
        sys->setPaused(paused);
}

void BurstEmitter(EmitterHandle h, uint32_t count) {
    assert(Engine::get().isRunning());
    if (auto* sys = Engine::get().particles().getEmitter(h))
        sys->burst(count);
}

// =========================================================================
//  Drawing 3D
// =========================================================================

void Draw(MeshHandle mesh, const Material& mat, const Mat4& transform) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().drawMesh(mesh, mat, transform);
}

void DrawSubMesh(MeshHandle mesh, uint32_t subMeshIndex,
                 const Material& mat, const Mat4& transform) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().drawSubMesh(mesh, subMeshIndex, mat, transform);
}

void DrawSkinned(MeshHandle mesh, const Material& mat, const Mat4& transform, const AnimationInstance& anim) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().drawSkinned(mesh, mat, transform, anim);
}

void DrawSkinned(MeshHandle mesh, const Material& mat, const Mat4& transform,
                 const AnimationBlender& blender) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().drawSkinned(mesh, mat, transform, blender);
}

void DrawSkinned(MeshHandle mesh, const Material& mat, const Mat4& transform, const Mat4* boneMatrices, uint32_t boneCount) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().drawSkinned(mesh, mat, transform, boneMatrices, boneCount);
}

void DrawSkinnedInstanced(MeshHandle mesh, const Material& mat,
                          const Mat4* transforms,
                          const AnimationInstance* const* anims,
                          uint32_t count) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().submitSkinnedInstances(mesh, mat, transforms, anims, count);
}

void DrawSkinnedInstancedShadow(MeshHandle mesh,
                                const Mat4* transforms,
                                const AnimationInstance* const* anims,
                                uint32_t count) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().submitSkinnedInstancesShadow(mesh, transforms, anims, count);
}

void DrawStaticInstanced(MeshHandle mesh, const Material& mat,
                         const Mat4* transforms, uint32_t count) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().submitStaticInstances(mesh, mat, transforms, count);
}

void DrawStaticInstancedShadow(MeshHandle mesh,
                               const Mat4* transforms,
                               uint32_t count) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().submitStaticInstancesShadow(mesh, nullptr, transforms, count);
}

void DrawStaticInstancedShadow(MeshHandle mesh, const Material& shadowMat,
                               const Mat4* transforms,
                               uint32_t count) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().submitStaticInstancesShadow(mesh, &shadowMat, transforms, count);
}

void DrawSkinnedInstanced(MeshHandle mesh, const Material& mat,
                          const std::vector<Mat4>& transforms,
                          const std::vector<AnimationInstance*>& anims) {
    auto count = static_cast<uint32_t>(std::min(transforms.size(), anims.size()));
    std::vector<const AnimationInstance*> ptrs(count);
    for (uint32_t i = 0; i < count; ++i)
        ptrs[i] = anims[i];
    DrawSkinnedInstanced(mesh, mat, transforms.data(), ptrs.data(), count);
}

void DrawSkinnedInstancedShadow(MeshHandle mesh,
                                const std::vector<Mat4>& transforms,
                                const std::vector<AnimationInstance*>& anims) {
    auto count = static_cast<uint32_t>(std::min(transforms.size(), anims.size()));
    std::vector<const AnimationInstance*> ptrs(count);
    for (uint32_t i = 0; i < count; ++i)
        ptrs[i] = anims[i];
    DrawSkinnedInstancedShadow(mesh, transforms.data(), ptrs.data(), count);
}

void DrawStaticInstanced(MeshHandle mesh, const Material& mat,
                         const std::vector<Mat4>& transforms) {
    DrawStaticInstanced(mesh, mat, transforms.data(), static_cast<uint32_t>(transforms.size()));
}

void DrawStaticInstancedShadow(MeshHandle mesh,
                               const std::vector<Mat4>& transforms) {
    DrawStaticInstancedShadow(mesh, transforms.data(), static_cast<uint32_t>(transforms.size()));
}

void DrawStaticInstancedShadow(MeshHandle mesh, const Material& shadowMat,
                               const std::vector<Mat4>& transforms) {
    DrawStaticInstancedShadow(mesh, shadowMat, transforms.data(), static_cast<uint32_t>(transforms.size()));
}

// =========================================================================
//  Drawing 2D
// =========================================================================

void DrawSprite(TexHandle tex, const Rect& dst,
                const Rect& src, Color tint, float rotation,
                ShaderHandle shader) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().drawSprite(tex, dst, src, tint, rotation, shader);
}

void DrawRect(const Rect& rect, Color color) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().drawRect(rect, color);
}

void DrawCircle(Vec2 center, float radius, Color color, int segments) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().drawCircle(center, radius, color, segments);
}

void DrawLine(Vec2 from, Vec2 to, float width, Color color) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().drawLine(from, to, width, color);
}

void DrawTriangle(Vec2 a, Vec2 b, Vec2 c, Color color) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().drawTriangle(a, b, c, color);
}

void DrawDepthDebug(TexHandle depthTex, const Rect& dst) {
    assert(Engine::get().isRunning());
    Engine::get().renderer().drawDepthDebug(depthTex, dst);
}

// =========================================================================
//  Frame Control
// =========================================================================

void BeginFrame() {
    Engine::get().beginFrame();

    auto now = std::chrono::steady_clock::now();
    g_delta = std::chrono::duration<float>(now - s_lastFrameTime).count();
    s_lastFrameTime = now;
    g_time += g_delta;

    SnapshotInput();
}

void EndFrame() {
    Engine::get().endFrame();
}

const FrameStats& GetFrameStats() {
    static FrameStats empty;
    return Engine::get().isRunning() ? Engine::get().renderer().lastFrameStats() : empty;
}

void PrintDebugInfo() {
    const FrameStats& stats = GetFrameStats();
    std::cout << "[Spt3D] DrawCalls=" << stats.drawCalls
              << " Triangles=" << stats.triangles
              << " Meshes=" << stats.meshCount << "\n";
    auto& res = Engine::get().resources();
    std::cout << "[Spt3D] Resources: count=" << res.resourceCount()
              << " memory=" << res.memoryUsage() << "\n";
}

} // namespace spt3d
