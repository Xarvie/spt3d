// spt3d/src/render/Renderer.h — Frame orchestrator + high-level draw API
// [THREAD: main] — Single-threaded access, no synchronization needed.
//
// Design:
//   Renderer is the top-level rendering coordinator. It owns a DrawList,
//   collects DrawItems during the frame, then sorts and flushes them
//   through the Pipeline's render passes.
//
//   Frame lifecycle:
//     1. beginFrame(w, h)          — reset stats, clear draw list
//     2. setCamera*() / submit*()  — user submits draw items
//     3. endFrame()                — compute sort keys, sort, flush all passes
//
//   The flush loop for each pass:
//     a. Bind render target (or screen)
//     b. Set viewport / scissor
//     c. Clear (if configured)
//     d. Compute viewProj from pass camera
//     e. Iterate sorted DrawItems matching this pass
//     f. For each item:
//        - Skip if material binding unchanged (same shader + state + textures)
//        - Apply RenderState (or pass override)
//        - Bind shader
//        - Bind textures
//        - Upload per-item uniforms (transform, color, skinning, etc.)
//        - Issue draw call
//
//   State change minimization:
//     The sort key groups items by pass → queue → shader → material.
//     The flush loop tracks "last bound" shader/state/textures and
//     skips redundant GL calls. GPUDevice's internal cache provides
//     a second layer of deduplication.
//
// High-level draw helpers:
//   drawMesh()        — submit a 3D mesh with material and transform
//   drawSkinnedMesh() — submit a skinned mesh with bone matrices
//   drawSprite()      — submit a 2D textured quad
//   drawQuad()        — submit a solid-color 2D quad
//   drawLine()        — submit a 2D line segment
//
//   These build DrawItems internally and add them to the DrawList.
//   They use built-in shaders and a shared dynamic mesh for 2D batching.
//
// 2D batching:
//   Sprites, quads, lines, and VG paths all go through a shared
//   dynamic mesh ("batch mesh"). During endFrame(), the Renderer
//   flushes accumulated 2D vertices into the dynamic mesh's VBO
//   in one glBufferSubData call, then issues batched draw calls
//   grouped by texture/material.
//
//   The batch mesh uses VertexLayout::UI() (pos + uv + color).
//   Maximum batch size is 16384 quads = 65536 vertices = ~2.5 MB.
#pragma once

#include "../Handle.h"
#include "../Types.h"
#include "DrawItem.h"
#include "GPUDevice.h"
#include "Material.h"
#include "RenderPass.h"
#include "CascadeShadowMap.h"
#include "PostFXStack.h"
#include "RTPool.h"

#include <cstdint>
#include <memory>

namespace spt3d {

class AnimationInstance;
class AnimationBlender;
class BatchBuilder;
class InstanceManager;
class Skybox;
class ParticleManager;

// =========================================================================
//  Renderer configuration
// =========================================================================

struct RendererConfig {
    uint32_t maxDrawItems     = 4096;   // initial DrawList capacity
    uint32_t maxBatchQuads    = 16384;  // max quads in 2D batch mesh
    Color    defaultClearColor = Colors::Black;
    bool     autoClearScreen  = true;   // auto-clear on beginFrame
    bool     enableAutoBatching = false; // auto-batch Draw() calls via BatchBuilder (P6)
};

// =========================================================================
//  Renderer
// =========================================================================

class Renderer {
public:
    Renderer();
    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // -----------------------------------------------------------------
    //  Lifecycle
    // -----------------------------------------------------------------

    /// Initialize the renderer. Must be called after GPUDevice::init().
    bool init(GPUDevice* gpu, const RendererConfig& config = {});

    /// Release all internal resources.
    void shutdown();

    // -----------------------------------------------------------------
    //  Frame lifecycle
    // -----------------------------------------------------------------

    /// Begin a new frame. Resets draw list and per-frame state.
    /// @param width   Framebuffer width in pixels
    /// @param height  Framebuffer height in pixels
    void beginFrame(int width, int height);

    /// End the frame: compute sort keys, sort, flush all passes.
    void endFrame();

    // -----------------------------------------------------------------
    //  Pipeline
    // -----------------------------------------------------------------

    /// Set the render pipeline. Takes effect on the next endFrame().
    /// The Pipeline object is copied — the caller can modify or
    /// destroy the original after this call.
    void setPipeline(const Pipeline& pipeline);

    /// Get the current pipeline (mutable, for per-frame camera updates).
    Pipeline& pipeline();
    const Pipeline& pipeline() const;

    // -----------------------------------------------------------------
    //  Camera (convenience — sets camera on pass 0)
    // -----------------------------------------------------------------

    /// Set the 3D camera for the main pass (pass 0).
    void setCamera(const Camera3D& cam);

    /// Set the 2D camera for the main pass (pass 0).
    void setCamera(const Camera2D& cam);

    /// Get the current 3D camera (modifiable).
    Camera3D& camera3D();

    /// Get the current 2D camera (modifiable).
    Camera2D& camera2D();

    // -----------------------------------------------------------------
    //  2D pass configuration
    // -----------------------------------------------------------------

    /// Set which pass index the 2D draw helpers (drawSprite, drawRect, etc.)
    /// emit their DrawItems into. Defaults to 0.
    ///
    /// When using Pipeline::Split2D3D(), call set2DPassIndex(1).
    /// When using Pipeline::CSMForwardOverlay() or ShadowForwardOverlay(),
    /// call set2DPassIndex(3) (pass 3 = overlay, after PostFX pass at index 2).
    void set2DPassIndex(uint8_t passIndex);

    /// Get the current 2D pass index.
    uint8_t get2DPassIndex() const;

    /// Set shadow map RT and light VP matrix + light direction.
    /// Light direction is used by Uber Shader UBO (FrameData.lightDir) for
    /// Blinn-Phong lighting, ensuring shadow map and lighting use the same source.
    void setShadowMap(RTHandle shadowRT, const Mat4& lightVP, const Vec3& lightDir);

    /// Set directional light color and ambient light color.
    /// Call once per frame before flush(). Defaults: color=(1,1,1), ambient=(0.4,0.38,0.35).
    void setLight(const Vec3& color, const Vec3& ambient);

    /// Set shadow bias parameters for the current frame.
    /// constantBias: tiny constant depth bias, fallback only (default 0.00001)
    /// normalBias:   normal-offset distance in world units (default 0.02)
    void setShadowBias(float constantBias, float normalBias);

    // -----------------------------------------------------------------
    //  CSM (Cascaded Shadow Maps)
    // -----------------------------------------------------------------

    /// Enable CSM. Creates the atlas RT and configures the pipeline.
    /// Supersedes any previously set single shadow map.
    /// @param config  CSM configuration (cascade count, resolution, etc.)
    void enableCSM(const CSMConfig& config);

    /// Disable CSM and revert to single shadow map mode.
    void disableCSM();

    /// Check if CSM is enabled.
    bool isCSMEnabled() const;

    /// Get the CSM atlas RT handle (for debug visualization).
    RTHandle getCSMAtlasRT() const;

    /// Get a reference to the CSM system for advanced configuration.
    const CascadeShadowMap* getCSM() const;

    /// Set light direction for CSM. Call this each frame before rendering.
    /// This is the preferred way to set light direction when CSM is enabled.
    /// @param lightDir  Direction FROM the light (e.g., sun pointing down = (0, -1, 0))
    void setCSMLightDir(const Vec3& lightDir);

    /// Set light color and ambient for CSM. Call this each frame before rendering.
    void setCSMLightColors(const Vec3& color, const Vec3& ambient);

    // -----------------------------------------------------------------
    //  Low-level submit
    // -----------------------------------------------------------------

    /// Submit a pre-built DrawItem.
    void submit(const DrawItem& item);

    /// Submit multiple pre-built DrawItems.
    void submit(const DrawItem* items, uint32_t count);

    /// Get direct access to the DrawList for advanced usage.
    DrawList& drawList();

    // -----------------------------------------------------------------
    //  High-level 3D draw helpers
    // -----------------------------------------------------------------

    /// Draw a mesh with a material and transform.
    void drawMesh(MeshHandle mesh, const Material& mat, const Mat4& transform);

    /// Draw a specific sub-mesh.
    void drawSubMesh(MeshHandle mesh, uint32_t subMeshIndex,
                     const Material& mat, const Mat4& transform);

    /// Draw a skinned mesh using an AnimationInstance.
    void drawSkinned(MeshHandle mesh, const Material& mat, const Mat4& transform,
                     const AnimationInstance& anim);

    /// Draw a skinned mesh using an AnimationBlender.
    void drawSkinned(MeshHandle mesh, const Material& mat, const Mat4& transform,
                     const AnimationBlender& blender);

    /// Draw a skinned mesh with raw bone matrices.
    void drawSkinned(MeshHandle mesh, const Material& mat, const Mat4& transform,
                     const Mat4* boneMatrices, uint32_t boneCount);

    // -----------------------------------------------------------------
    //  Instanced skinned rendering (GPU-driven)
    //
    //  These methods pack bone matrices into a palette texture and
    //  model matrices into an instance VBO, then submit a single
    //  instanced draw call. Used for character crowds, armies, etc.
    // -----------------------------------------------------------------

    /// Submit instanced skinned meshes for the main pass.
    /// @param mesh       Shared mesh handle (all instances use the same mesh)
    /// @param mat        Material template (textures[0] = albedo, textures[1] will be set to bone tex)
    /// @param transforms Array of model matrices (one per instance)
    /// @param anims      Array of AnimationInstance pointers (one per instance, can be nullptr)
    /// @param count      Number of instances
    void submitSkinnedInstances(MeshHandle mesh, const Material& mat,
                                const Mat4* transforms,
                                const AnimationInstance* const* anims,
                                uint32_t count);

    /// Submit instanced skinned meshes for the shadow pass.
    /// Uses InstancedShadowDepth shader automatically.
    void submitSkinnedInstancesShadow(MeshHandle mesh,
                                      const Mat4* transforms,
                                      const AnimationInstance* const* anims,
                                      uint32_t count);

    /// Submit static (non-skinned) instanced meshes.
    /// Use with a material created from StaticInstanced shader.
    void submitStaticInstances(MeshHandle mesh, const Material& mat,
                               const Mat4* transforms, uint32_t count);

    /// Submit static (non-skinned) instanced meshes for the shadow pass.
    /// Uses StaticInstancedShadowDepth shader automatically (or custom material if provided).
    void submitStaticInstancesShadow(MeshHandle mesh, const Material* userShadowMat,
                                     const Mat4* transforms, uint32_t count);

    // -----------------------------------------------------------------
    //  High-level 2D draw helpers
    //
    //  These accumulate geometry into the 2D batch. The batch is
    //  flushed automatically during endFrame().
    //
    //  All 2D coordinates are in the Camera2D's coordinate space.
    //  If no Camera2D is set, coordinates are in pixels with origin
    //  at top-left (standard 2D convention).
    // -----------------------------------------------------------------

    /// Draw a textured sprite.
    /// @param tex     Texture handle
    /// @param dst     Destination rect in world/screen coords
    /// @param src     Source rect in UV coords [0,1] (default = full texture)
    /// @param tint    Color tint (multiplied with texture color)
    /// @param rotation Rotation in radians around the center of dst
    /// @param shader  Optional custom shader override (default = Sprite2D)
    void drawSprite(TexHandle tex, const Rect& dst,
                    const Rect& src = {0, 0, 1, 1},
                    Color tint = Colors::White,
                    float rotation = 0.0f,
                    ShaderHandle shader = {});

    /// Draw a solid-color rectangle.
    void drawRect(const Rect& rect, Color color);

    /// Draw a solid-color filled circle (approximated as a polygon).
    void drawCircle(Vec2 center, float radius, Color color, int segments = 32);

    /// Draw a line segment with a given width.
    void drawLine(Vec2 from, Vec2 to, float width, Color color);

    /// Draw a triangle (three vertices, solid color).
    void drawTriangle(Vec2 a, Vec2 b, Vec2 c, Color color);

    /// Draw a depth texture as grayscale visualization.
    /// Uses the DepthVisualize builtin shader which replicates
    /// the depth R channel to RGB for proper grayscale display.
    void drawDepthDebug(TexHandle depthTex, const Rect& dst);

    // -----------------------------------------------------------------
    //  State queries
    // -----------------------------------------------------------------

    /// Get the last frame's statistics.
    const FrameStats& lastFrameStats() const;

    /// Get current framebuffer dimensions.
    int frameWidth() const;
    int frameHeight() const;

    /// Get the GPUDevice.
    GPUDevice* gpu() const;

    /// Is the renderer initialized and ready?
    bool isReady() const;

    // -----------------------------------------------------------------
    //  Post-Processing (PostFX)
    //
    //  Phase 1: Blit passthrough infrastructure.
    //  Future phases add Bloom, Tone Mapping, FXAA, etc.
    // -----------------------------------------------------------------

    /// Get the PostFX stack (for configuring effects and parameters).
    PostFXStack& postfxStack();
    const PostFXStack& postfxStack() const;

    /// Enable/disable the entire PostFX stack.
    /// When disabled, geometry renders directly to screen (zero overhead).
    void setPostFXActive(bool active);

    /// Check if PostFX is active.
    bool isPostFXActive() const;

    // -----------------------------------------------------------------
    //  Skybox
    // -----------------------------------------------------------------

    /// Attach a Skybox that will be drawn automatically at the start of every
    /// main 3D geometry pass (after FBO bind + clear, before geometry items).
    /// Pass nullptr to detach. The Skybox object must outlive the Renderer.
    void setSkybox(Skybox* sky);

    // -----------------------------------------------------------------
    //  Particles
    // -----------------------------------------------------------------

    /// Attach a ParticleManager that will be updated and rendered automatically.
    /// Particles are drawn at the end of every main 3D geometry pass
    /// (after geometry items, before onPassEnd). Pass nullptr to detach.
    /// The ParticleManager object must outlive the Renderer.
    void setParticleManager(ParticleManager* pm);

    // -----------------------------------------------------------------
    //  Material Handle storage
    // -----------------------------------------------------------------

    MaterialHandle createMaterial(const Material& mat);
    const Material* getMaterial(MaterialHandle h) const;
    Material* getMaterial(MaterialHandle h);
    void updateMaterial(MaterialHandle h, const Material& mat);
    void destroyMaterial(MaterialHandle h);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;

};

} // namespace spt3d