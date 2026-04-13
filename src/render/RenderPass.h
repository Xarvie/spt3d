// spt3d/src/render/RenderPass.h — RenderPass + Pipeline configuration
// [THREAD: main] — Single-threaded access, no synchronization needed.
//
// Design:
//   A RenderPass describes one rendering stage: which target to draw to,
//   which camera to use, how to clear, and which DrawItems to include.
//
//   A Pipeline is an ordered sequence of RenderPasses that defines the
//   full rendering strategy for a frame. The Renderer iterates passes
//   in order, filters DrawItems by pass index, and flushes them.
//
// Pass filtering:
//   Each DrawItem has material.passIndex. Each RenderPass has an index
//   (its position in the Pipeline). The Renderer only draws items whose
//   passIndex matches the current pass.
//
//   For convenience, pass 0 is the "default" pass. Items that don't
//   explicitly set a passIndex will be drawn in pass 0.
//
// Multi-pass examples:
//   - Forward rendering:  [0: opaque+transparent to screen]
//   - Shadow + forward:   [0: shadow depth, 1: opaque+transparent]
//   - Shadow + PostFX:    [0: shadow, 1: 3D→sceneRT, 2: PostFX→screen, 3: 2D overlay]
//   - Split 2D/3D:        [0: 3D world, 1: 2D overlay]
//
// Pipeline presets:
//   Pipeline::Simple()              — single Geometry pass to screen
//   Pipeline::ShadowForward()       — shadow depth → forward (Geometry)
//   Pipeline::Split2D3D()           — 3D Geometry → 2D Overlay
//   Pipeline::ShadowForwardOverlay()— shadow → 3D → PostFX → 2D overlay
//   Pipeline::CSMForwardOverlay()   — CSM shadow → 3D → PostFX → 2D overlay
//
// Camera binding:
//   Each pass can reference a Camera3D, Camera2D, or neither (for
//   fullscreen passes). The Renderer computes viewProj from the
//   bound camera and uploads it as a per-pass uniform.
//
//   Raw pointers are used because cameras are typically stack/member
//   variables with lifetimes exceeding the frame. The Renderer reads
//   the camera once at the start of each pass — no dangling risk
//   within a single-threaded frame.
#pragma once

#include "../Handle.h"
#include "../Types.h"
#include "../RenderEnums.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace spt3d {

class GPUDevice;

// =========================================================================
//  RenderPass
// =========================================================================

struct RenderPass {
    // --- Pass type ---
    enum class Type : uint8_t {
        Geometry,    // 3D geometry (auto-redirected to sceneRT when PostFX active)
        Overlay,     // 2D overlay (always renders to screen, after PostFX)
        PostFX       // Post-processing node (sceneRT → screen, first-class citizen)
    };
    Type type = Type::Geometry;

    // --- Identity ---
    std::string name;           // debug label ("shadow", "opaque", "ui")
    uint8_t     index = 0;      // pass index (matches DrawItem.material.passIndex)

    // --- Target ---
    RTHandle    target;         // kNullRT = default framebuffer (screen)

    // --- Camera ---
    // Exactly one should be non-null (or both null for fullscreen passes).
    //
    // ⚠️ Lifetime contract: camera3D/camera2D are raw pointers. The pointed-to
    // Camera object MUST outlive all frames where this Pipeline/RenderPass is
    // active. Typical safe pattern: use a class-member or function-scope Camera.
    // Never pass a temporary or stack-local that dies before flush().
    const Camera3D* camera3D = nullptr;
    const Camera2D* camera2D = nullptr;

    // --- Clear ---
    uint32_t clearFlags = 0;    // bitmask: GPUDevice::kClearColor | kClearDepth | kClearStencil
    Color    clearColor = Colors::Black;
    float    clearDepth = 1.0f;

    // --- Sorting ---
    SortMode sortMode = SortMode::FrontToBack;

    // --- Viewport override ---
    // If width > 0, overrides the default viewport (full target size).
    // Useful for shadow atlas sub-regions, split-screen, etc.
    int vpX = 0, vpY = 0, vpWidth = 0, vpHeight = 0;

    // --- Queue filter ---
    // Only DrawItems with renderQueue in [minQueue, maxQueue] are drawn.
    // Defaults to full range (draw everything assigned to this pass).
    uint8_t minQueue = 0;
    uint8_t maxQueue = 255;

    // -----------------------------------------------------------------
    //  Pass callbacks (advanced / post-processing use)
    // -----------------------------------------------------------------

    using PassCallback = std::function<void(GPUDevice*, const RenderPass&)>;

    /// Called after target/viewport/scissor/clear are set, before any DrawItem
    /// is flushed. Use this to upload per-pass custom uniforms, bind extra
    /// textures, or set up shader state that the built-in system doesn't cover.
    ///
    /// Example:
    ///   pass.onPassBegin = [](GPUDevice* gpu, const RenderPass& p) {
    ///       gpu->setUniform(mySSAOIdx, ssaoTexture);
    ///       gpu->setUniform(myBloomIdx, bloomRT);
    ///   };
    PassCallback onPassBegin;

    /// Called after all matching DrawItems have been flushed.
    /// Use this for pass-level cleanup or readback.
    PassCallback onPassEnd;

    // --- Per-pass state override ---
    // If set, forces this RenderState for ALL items in the pass
    // (useful for shadow depth: force depth-only, no blend).
    // If null, each item uses its Material's state.
    const RenderState* stateOverride = nullptr;

    // --- CSM support ---
    // If true, this pass is a CSM shadow atlas pass. The Renderer will
    // iterate over cascades internally, setting viewport per cascade.
    bool isCSMShadowPass = false;

    // --- Scissor ---
    int scissorX = 0, scissorY = 0, scissorW = 0, scissorH = 0;

    // -----------------------------------------------------------------
    //  Builder pattern for fluent construction
    // -----------------------------------------------------------------

    RenderPass& setName(const std::string& n)  { name = n; return *this; }
    RenderPass& setIndex(uint8_t i)            { index = i; return *this; }
    RenderPass& setType(Type t)                { type = t; return *this; }
    RenderPass& setTarget(RTHandle rt)         { target = rt; return *this; }
    RenderPass& setCamera(const Camera3D* cam) { camera3D = cam; camera2D = nullptr; return *this; }
    RenderPass& setCamera(const Camera2D* cam) { camera2D = cam; camera3D = nullptr; return *this; }
    RenderPass& setClear(uint32_t flags, Color color = Colors::Black, float depth = 1.0f) {
        clearFlags = flags; clearColor = color; clearDepth = depth; return *this;
    }
    RenderPass& setSort(SortMode mode)         { sortMode = mode; return *this; }
    RenderPass& setViewport(int x, int y, int w, int h) {
        vpX = x; vpY = y; vpWidth = w; vpHeight = h; return *this;
    }
    RenderPass& setQueueRange(uint8_t mn, uint8_t mx) { minQueue = mn; maxQueue = mx; return *this; }
    RenderPass& setStateOverride(const RenderState* s) { stateOverride = s; return *this; }
    RenderPass& setCSMShadow(bool csm) { isCSMShadowPass = csm; return *this; }
    RenderPass& setScissor(int x, int y, int w, int h) {
        scissorX = x; scissorY = y; scissorW = w; scissorH = h; return *this;
    }

    // -----------------------------------------------------------------
    //  Helpers
    // -----------------------------------------------------------------

    bool hasViewportOverride() const { return vpWidth > 0 && vpHeight > 0; }
    bool hasScissor() const          { return scissorW > 0 && scissorH > 0; }
    bool isScreenTarget() const      { return !target.Valid(); }
    bool isFullscreen() const        { return camera3D == nullptr && camera2D == nullptr; }
};

// =========================================================================
//  Pipeline — ordered sequence of render passes
// =========================================================================

class Pipeline {
public:
    Pipeline() = default;

    // -----------------------------------------------------------------
    //  Pass management
    // -----------------------------------------------------------------

    /// Add a pass to the pipeline. Returns a reference for further configuration.
    /// The pass index is automatically assigned based on insertion order.
    RenderPass& addPass(const std::string& name = "") {
        RenderPass pass;
        pass.name  = name;
        pass.index = static_cast<uint8_t>(m_passes.size());
        m_passes.push_back(std::move(pass));
        return m_passes.back();
    }

    /// Add a pre-configured pass.
    void addPass(RenderPass pass) {
        pass.index = static_cast<uint8_t>(m_passes.size());
        m_passes.push_back(std::move(pass));
    }

    /// Get pass by index.
    RenderPass& pass(uint8_t index) { return m_passes[index]; }
    const RenderPass& pass(uint8_t index) const { return m_passes[index]; }

    /// Number of passes.
    uint8_t passCount() const { return static_cast<uint8_t>(m_passes.size()); }

    /// Iterate passes in order.
    auto begin() { return m_passes.begin(); }
    auto end()   { return m_passes.end(); }
    auto begin() const { return m_passes.begin(); }
    auto end()   const { return m_passes.end(); }

    const RenderPass* data() const { return m_passes.data(); }

    /// Clear all passes.
    void clear() { m_passes.clear(); }

    // -----------------------------------------------------------------
    //  Preset factories
    // -----------------------------------------------------------------

    /// Single pass to screen with color+depth clear.
    /// Suitable for simple scenes (demos, prototypes).
    static Pipeline Simple(Color clearColor = Colors::Black) {
        Pipeline p;
        p.addPass("main")
            .setType(RenderPass::Type::Geometry)
            .setClear(GPUDevice::kClearColor | GPUDevice::kClearDepth, clearColor)
            .setSort(SortMode::FrontToBack);
        return p;
    }

    /// Shadow depth pass → forward pass.
    /// Pass 0: renders shadow casters to a depth-only RT.
    /// Pass 1: renders the scene to screen with shadow sampling.
    static Pipeline ShadowForward(RTHandle shadowRT, Color clearColor = Colors::Black) {
        Pipeline p;

        // Pass 0: shadow depth
        p.addPass("shadow")
            .setType(RenderPass::Type::Geometry)
            .setTarget(shadowRT)
            .setClear(GPUDevice::kClearDepth, Color{}, 1.0f)
            .setSort(SortMode::FrontToBack)
            .setStateOverride(&kShadowStateBack)
            .setQueueRange(RenderQueue::Opaque, RenderQueue::AlphaTest);

        // Pass 1: forward
        p.addPass("forward")
            .setType(RenderPass::Type::Geometry)
            .setClear(GPUDevice::kClearColor | GPUDevice::kClearDepth, clearColor)
            .setSort(SortMode::FrontToBack);

        return p;
    }

    /// Split 2D and 3D into separate passes.
    /// Pass 0: 3D world (opaque + transparent) with depth.
    /// Pass 1: 2D overlay (sprites, UI, VG) without depth.
    static Pipeline Split2D3D(Color clearColor = Colors::Black) {
        Pipeline p;

        // Pass 0: 3D
        p.addPass("3d")
            .setType(RenderPass::Type::Geometry)
            .setClear(GPUDevice::kClearColor | GPUDevice::kClearDepth, clearColor)
            .setSort(SortMode::FrontToBack)
            .setQueueRange(0, RenderQueue::Additive);

        // Pass 1: 2D overlay (no depth clear — preserves 3D depth for optional depth-tested UI)
        p.addPass("2d")
            .setType(RenderPass::Type::Overlay)
            .setSort(SortMode::BackToFront)
            .setQueueRange(RenderQueue::Overlay, 255);

        return p;
    }

    /// Shadow + 3D forward + 2D overlay (Unity-style Screen Space Overlay).
    /// Pass 0: Shadow depth (render casters to shadow RT).
    /// Pass 1: 3D forward (render scene to screen with shadows).
    /// Pass 2: 2D overlay (UI/HUD in screen space, no camera, orthographic projection).
    static Pipeline ShadowForwardOverlay(RTHandle shadowRT, Color clearColor = Colors::Black) {
        Pipeline p;

        // Pass 0: shadow depth
        p.addPass("shadow")
            .setType(RenderPass::Type::Geometry)
            .setTarget(shadowRT)
            .setClear(GPUDevice::kClearDepth, Color{}, 1.0f)
            .setSort(SortMode::FrontToBack)
            .setStateOverride(&kShadowStateBack)
            .setQueueRange(RenderQueue::Opaque, RenderQueue::AlphaTest);

        // Pass 1: 3D forward
        p.addPass("3d")
            .setType(RenderPass::Type::Geometry)
            .setClear(GPUDevice::kClearColor | GPUDevice::kClearDepth, clearColor)
            .setSort(SortMode::FrontToBack)
            .setQueueRange(0, RenderQueue::Additive);

        // Pass 2: PostFX (sceneRT → screen)
        p.addPass("postfx")
            .setType(RenderPass::Type::PostFX);

        // Pass 3: 2D overlay (screen space, after PostFX)
        p.addPass("overlay")
            .setType(RenderPass::Type::Overlay)
            .setSort(SortMode::BackToFront)
            .setQueueRange(RenderQueue::Overlay, 255);

        return p;
    }

    /// CSM Shadow + 3D forward + 2D overlay (Cascaded Shadow Maps).
    /// Pass 0: CSM shadow atlas (Renderer internally loops over cascades).
    /// Pass 1: 3D forward (render scene to screen with CSM shadows).
    /// Pass 2: 2D overlay (UI/HUD in screen space, no camera, orthographic projection).
    static Pipeline CSMForwardOverlay(RTHandle shadowAtlasRT, Color clearColor = Colors::Black) {
        Pipeline p;

        // Pass 0: CSM shadow atlas
        p.addPass("csm_shadow")
            .setType(RenderPass::Type::Geometry)
            .setTarget(shadowAtlasRT)
            .setClear(GPUDevice::kClearDepth, Color{}, 1.0f)
            .setSort(SortMode::FrontToBack)
            .setStateOverride(&kShadowStateFront)
            .setCSMShadow(true)
            .setQueueRange(RenderQueue::Opaque, RenderQueue::AlphaTest);

        // Pass 1: 3D forward
        p.addPass("3d")
            .setType(RenderPass::Type::Geometry)
            .setClear(GPUDevice::kClearColor | GPUDevice::kClearDepth, clearColor)
            .setSort(SortMode::FrontToBack)
            .setQueueRange(0, RenderQueue::Additive);

        // Pass 2: PostFX (sceneRT → screen)
        p.addPass("postfx")
            .setType(RenderPass::Type::PostFX);

        // Pass 3: 2D overlay (screen space, after PostFX)
        p.addPass("overlay")
            .setType(RenderPass::Type::Overlay)
            .setSort(SortMode::BackToFront)
            .setQueueRange(RenderQueue::Overlay, 255);

        return p;
    }

private:
    std::vector<RenderPass> m_passes;

    // Shared shadow depth render states (used by Pipeline factory methods).
    // CSM uses front-face culling to prevent self-shadowing (peter-panning).
    static const RenderState kShadowStateBack;
    static const RenderState kShadowStateFront;

    // GPUDevice clear flag constants (duplicated here to avoid
    // including GPUDevice.h — these values are stable).
    struct GPUDevice {
        static constexpr uint32_t kClearColor   = 0x01;
        static constexpr uint32_t kClearDepth   = 0x02;
        static constexpr uint32_t kClearStencil = 0x04;
    };
};

} // namespace spt3d
