// spt3d/Spt3D.h — Master public API
// C++17 · Single-threaded execution · Handle-based resources
//
// This is the single entry point for the Spt3D engine. Users include
// this header and call free functions in the spt3d:: namespace.
//
// Initialization flow:
//   1. spt3d::Init(config)       — create platform, GL context, GPU device, renderer
//   2. spt3d::Run(tick)          — enter main loop (calls tick every frame)
//      — or —
//   2. while (!ShouldQuit()) { BeginFrame(); ... EndFrame(); }   — manual loop
//   3. spt3d::Shutdown()         — destroy everything in reverse order
//
// Rendering flow (inside tick / manual loop):
//   spt3d::BeginFrame();
//   spt3d::SetCamera(cam);
//   spt3d::Draw(mesh, material, transform);
//   spt3d::DrawSkinned(mesh, material, transform, animInstance);
//   spt3d::DrawSprite(tex, dst, src, tint);
//   spt3d::DrawRect(rect, color);
//   spt3d::EndFrame();
//
// Resource creation:
//   auto mesh   = spt3d::CreateMesh(meshData);
//   auto tex    = spt3d::CreateTexture(texData);
//   auto shader = spt3d::CreateShader(shaderDesc);
//   auto rt     = spt3d::CreateRT(w, h, Fmt::RGBA8);
//   // ... use handles in materials and draw calls ...
//   spt3d::DestroyMesh(mesh);  // explicit cleanup (or auto on Shutdown)
#pragma once

// =========================================================================
//  Core types
// =========================================================================
#include "src/Types.h"
#include "src/Handle.h"
#include <memory>

// =========================================================================
//  Platform
// =========================================================================
#include "src/platform/Platform.h"

// =========================================================================
//  Core utilities
// =========================================================================
#include "src/core/Signal.h"

// =========================================================================
//  Resource system (CPU-side)
// =========================================================================
#include "src/resource/MeshData.h"
#include "src/resource/TextureData.h"
#include "src/resource/ResHandle.h"
#include "src/resource/ResRef.h"
#include "src/resource/LoadResult.h"
#include "src/resource/ResourceSystem.h"

// =========================================================================
//  VFS
// =========================================================================
#include "src/vfs/VirtualFileSystem.h"
#include "src/vfs/IFileSystemProvider.h"

// =========================================================================
//  Animation
// =========================================================================
#include "src/animation/SkeletonData.h"
#include "src/animation/AnimationData.h"
#include "src/animation/AnimationInstance.h"
#include "src/animation/AnimationBlender.h"

// =========================================================================
//  Render module (public API — internal headers minimized)
// =========================================================================
#include "src/render/ShaderDesc.h"
#include "src/render/Material.h"
#include "src/render/RenderPass.h"
#include "src/render/GPUDevice.h"  // FrameStats, RTHandle, GPUDevice::kClear*
#include "src/render/VariantKey.h"   // Uber Shader variant descriptor
#include "src/render/CascadeShadowMap.h"  // CSM configuration and system
#include "src/render/PostFXStack.h"      // PostFX types and parameters (Phase 1)
#include "src/render/Skybox.h"           // Skybox rendering
#include "src/render/ParticleManager.h"   // GPU particle system manager

namespace spt3d {

// =========================================================================
//  App config
// =========================================================================

struct AppConfig {
    std::string_view title      = "SptGame";
    int              width      = 800;
    int              height     = 600;
    bool             highDpi    = true;
    bool             resizable  = true;
    bool             vsync      = true;
    int              msaa       = 0;
    Color            clearColor = Colors::Black;
    std::string_view canvas     = "#canvas";
    int              targetFps  = 60;
};

// =========================================================================
//  Lifecycle
// =========================================================================

/// Initialize engine: platform → GL context → GPUDevice → Renderer → ResourceSystem.
/// Returns false on failure (no valid GL context, etc.).
bool Init(const AppConfig& cfg = {});

/// Enter the main loop with a user tick callback.
/// The callback receives delta time. Rendering is bracketed automatically:
///   BeginFrame → tick(dt) → EndFrame → swap
/// Pass targetFps=0 to use vsync timing (default from AppConfig).
void Run(std::function<void(float dt)> tick, int targetFps = 0);

/// Enter the main loop with a bare tick callback (no dt parameter).
/// Delta time is available via spt3d::Delta().
void Run(std::function<void()> tick, int targetFps = 0);

/// Set target frame rate (1-60). wx: calls wx.setPreferredFramesPerSecond.
/// SDL3: updates frame limiter. Web: no-op (vsync governs).
void SetTargetFps(int fps);

/// Shutdown everything in reverse order. Safe to call multiple times.
void Shutdown();

/// Request quit (sets the quit flag; actual exit happens after current frame).
void Quit();

/// Check if quit has been requested.
bool ShouldQuit();

// =========================================================================
//  Frame control (for manual loop — not needed when using Run())
// =========================================================================

/// Begin a new frame: poll events, reset stats, clear draw list.
void BeginFrame();

/// End the frame: sort, flush, swap buffers.
void EndFrame();

// =========================================================================
//  Window
// =========================================================================

int   ScreenW();
int   ScreenH();
int   RenderW();
int   RenderH();
float DPR();
bool  Focused();
bool  IsFullscreen();
void  ToggleFullscreen();

// =========================================================================
//  Timing
// =========================================================================

float  Delta();
double Time();
int    FPS();

// =========================================================================
//  Platform events
// =========================================================================

Signal<int, int>&         OnResize();
Signal<>&                 OnFocusGain();
Signal<>&                 OnFocusLost();
Signal<>&                 OnQuit();
Signal<std::string_view>& OnDropFile();

// =========================================================================
//  Input
// =========================================================================

/// Check if a key is currently held down (e.g., "KeyW", "Space", "ArrowUp").
bool IsKeyDown(const std::string& key);

/// Get mouse delta since last frame (consumed each call).
void GetMouseDelta(float& dx, float& dy);

/// Lock mouse to window center (FPS camera mode). Call with true to lock.
void SetMouseLock(bool locked);

struct TouchState {
    int id = -1;
    float x = 0.0f;
    float y = 0.0f;
    bool active = false;
};

/// Get number of active touches.
int GetTouchCount();

/// Get touch state by index (0..GetTouchCount()-1).
const TouchState& GetTouch(int index);

/// Get mouse button state: 0=left, 1=middle, 2=right.
bool IsMouseDown(int button);

/// Get mouse position in screen pixels.
void GetMousePos(float& x, float& y);

/// Get mouse wheel delta since last frame (consumed each call).
void GetMouseWheel(float& dx, float& dy);

// =========================================================================
//  Camera
// =========================================================================

/// Set the 3D camera for the current frame's main pass.
void SetCamera(const Camera3D& cam);

/// Set the 2D camera for the current frame's main pass.
void SetCamera(const Camera2D& cam);

/// Get the current 3D camera (modifiable).
/// Advanced: prefer SetCamera() for Lua-friendly usage.
Camera3D& GetCamera3D();

/// Get the current 2D camera (modifiable). Auto-initialized to screen center.
/// Advanced: prefer SetCamera() for Lua-friendly usage.
Camera2D& GetCamera2D();

// =========================================================================
//  Pipeline
// =========================================================================

/// Set the render pipeline. Persists until changed.
void SetPipeline(const Pipeline& pipeline);

/// Get a reference to the current pipeline (for per-frame camera updates on sub-passes).
/// Advanced: prefer SetPipeline() + SetPassCamera() for Lua-friendly usage.
Pipeline& GetPipeline();

/// Set camera for a specific render pass (by pass index).
void SetPassCamera(uint8_t passIndex, const Camera3D& cam);
void SetPassCamera(uint8_t passIndex, const Camera2D& cam);

/// Set which pass index 2D draw helpers emit into. Default is 0.
/// Call Set2DPassIndex(1) when using Pipeline::Split2D3D().
/// Call Set2DPassIndex(3) when using Pipeline::CSMForwardOverlay() or ShadowForwardOverlay().
void Set2DPassIndex(uint8_t passIndex);

/// Get the current 2D pass index.
uint8_t Get2DPassIndex();

/// Set shadow map RT + light view-projection matrix for current frame.
/// Set shadow map RT + light VP matrix + light direction (must match lightCam look direction).
void SetShadowMap(RTHandle shadowRT, const Mat4& lightVP, const Vec3& lightDir);

/// Set shadow bias parameters for current frame.
/// constantBias: tiny constant depth bias, fallback only (default 0.00001)
/// normalBias:   normal-offset distance in world units (default 0.02)
void SetShadowBias(float constantBias, float normalBias);

/// Set directional light color and ambient fill light.
/// Shadows only block direct light; ambient always shows through.
/// Default: color=(1,1,1), ambient=(0.4, 0.38, 0.35) — bright daylight.
void SetLight(const Vec3& color, const Vec3& ambient);

// =========================================================================
//  CSM (Cascaded Shadow Maps)
// =========================================================================

/// Enable CSM. Creates the atlas RT and configures the pipeline.
/// Supersedes any previously set single shadow map.
void EnableCSM(const CSMConfig& config);

/// Disable CSM and revert to single shadow map mode.
void DisableCSM();

/// Check if CSM is enabled.
bool IsCSMEnabled();

/// Set light direction for CSM (automatic cascade matrix computation).
/// Call once per frame before draw calls.
void SetCSMLight(const Vec3& lightDir,
                 const Vec3& color = Vec3(1.0f),
                 const Vec3& ambient = Vec3(0.4f, 0.38f, 0.35f));

/// Set CSM bias parameters.
void SetCSMBias(float depthBias, float normalBias);

/// Get the CSM atlas RT handle (for debug visualization).
RTHandle GetCSMAtlasRT();

/// Get a reference to the CSM system for advanced configuration.
const CascadeShadowMap* GetCSM();

/// Set up a complete CSM pipeline (convenience function).
void SetupCSMPipeline(const CSMConfig& config, Color clearColor = Colors::Black);

// =========================================================================
//  Post-Processing (PostFX)
//
//  Phase 1: Blit passthrough infrastructure.
//  Future phases add Bloom, Tone Mapping, FXAA, etc.
// =========================================================================

/// Get the PostFX parameter block (modify between frames).
/// Advanced: prefer individual Set* functions below for Lua-friendly usage.
PostFXParams& GetPostFXParams();

/// Enable/disable the entire PostFX stack.
/// When disabled, geometry renders directly to screen (zero overhead).
void SetPostFXActive(bool active);

/// Check if PostFX is active.
bool IsPostFXActive();

/// Enable/disable a specific PostFX effect (for future phases).
void SetPostFXEnabled(PostFXType type, bool enabled);

/// Check if a specific PostFX effect is enabled (for future phases).
bool IsPostFXEnabled(PostFXType type);

/// Convenience function to enable Bloom with default parameters.
/// Equivalent to: SetPostFXEnabled(PostFXType::Bloom, true) + configure params.
void EnableBloom(float threshold = 1.0f, float intensity = 0.8f,
                 int iterations = 4);

// --- Individual PostFX parameter setters (Lua-friendly) ---

void SetToneMapMode(uint8_t mode);
void SetExposure(float exposure);
void SetBloomParams(float threshold, float intensity, float radius = 0.5f, int iterations = 4);
void SetVignette(float intensity, float smoothness);
void SetColorAdjust(float brightness, float contrast, float saturation, const Vec3& balance = Vec3(1.0f));
void SetFXAAParams(float spanMax = 8.0f, float reduceMin = 0.0078125f, float reduceMul = 0.125f);
void SetFilmGrain(float intensity, float size = 1.6f);

// =========================================================================
//  Skybox
//
//  Equirectangular skybox rendering. Uses a single 2:1 aspect ratio
//  panorama texture (e.g., 2048x1024 PNG).
// =========================================================================

/// Get the Skybox reference (for advanced configuration).
/// Advanced: prefer individual Set* functions below for Lua-friendly usage.
Skybox& GetSkybox();

void SetSkyboxTexture(TexHandle texture);
void SetSkyboxIntensity(float intensity);
void SetSkyboxRotation(float radians);
void SetSkyboxEnabled(bool enabled);
void SetSkyboxConfig(const SkyboxConfig& config);

// =========================================================================
//  GPU Particles
//
//  Transform-Feedback driven GPU particle system. Create emitters with
//  config + params, everything else (update, render, lifecycle) is
//  handled automatically by the engine.
// =========================================================================

/// Create a particle emitter. Returns a handle (kNullEmitter on failure).
EmitterHandle CreateEmitter(const GPUParticleSystem::Config& config);

/// Destroy a particle emitter by handle.
void DestroyEmitter(EmitterHandle h);

/// Set full emitter parameter block (position, forces, life, velocity, colors, etc.).
void SetEmitterParams(EmitterHandle h, const ParticleEmitterData& params);

/// Set emitter world position.
void SetEmitterPosition(EmitterHandle h, const Vec3& pos);

/// Set global force applied to all particles (e.g., gravity).
void SetEmitterForce(EmitterHandle h, const Vec3& force);

/// Set emitter shape and size.
void SetEmitterShape(EmitterHandle h, EmitterShape shape, const Vec3& size = Vec3(1.0f));

/// Set size/velocity curves (baked to GPU lookup texture).
void SetEmitterParamCurves(EmitterHandle h,
                           const ParticleParamCurve& sizeCurve,
                           const ParticleParamCurve& velocityCurve);

/// Set color gradient over lifetime (baked to GPU lookup texture).
void SetEmitterColorGradient(EmitterHandle h, const ParticleParamGradient& gradient);

/// Enable/disable param texture sampling (curves + gradient).
void EnableEmitterParamTextures(EmitterHandle h, bool enable);

/// Get max particle count for an emitter. Returns 0 if handle is invalid.
uint32_t GetEmitterMaxParticles(EmitterHandle h);

/// Set velocity damping factor (0 = no damping, higher = more drag).
void SetEmitterDamping(EmitterHandle h, float damping);

/// Set emission rate in particles per second (0 = emit all every frame).
void SetEmitterEmissionRate(EmitterHandle h, float particlesPerSec);

/// Set simulation space (World or Local). In Local space, particles follow the emitter.
void SetEmitterSimulationSpace(EmitterHandle h, SimulationSpace space);

/// Pause or resume particle simulation.
void SetEmitterPaused(EmitterHandle h, bool paused);

/// Emit a burst of particles on the next frame.
void BurstEmitter(EmitterHandle h, uint32_t count);

// =========================================================================
//  3D Draw
// =========================================================================

/// Draw a mesh with a material and transform.
void Draw(MeshHandle mesh, const Material& mat, const Mat4& transform);

/// Draw a specific sub-mesh.
void DrawSubMesh(MeshHandle mesh, uint32_t subMeshIndex,
                 const Material& mat, const Mat4& transform);

/// Draw a skinned mesh using an AnimationInstance.
void DrawSkinned(MeshHandle mesh, const Material& mat, const Mat4& transform,
                 const AnimationInstance& anim);

/// Draw a skinned mesh using an AnimationBlender.
void DrawSkinned(MeshHandle mesh, const Material& mat, const Mat4& transform,
                 const AnimationBlender& blender);

/// Draw a skinned mesh with raw bone matrices.
void DrawSkinned(MeshHandle mesh, const Material& mat, const Mat4& transform,
                 const Mat4* boneMatrices, uint32_t boneCount);

/// Draw N skinned instances in a single GPU draw call.
///
/// Internally this:
///   1. Packs all bone matrices for all instances into a RGBA32F bone palette texture.
///   2. Packs model matrices into a per-instance VBO attached to the mesh.
///   3. Submits one DrawItem with instanceCount = count.
///
/// @param mesh        GPU mesh handle (fox mesh)
/// @param mat         Material from CreateInstancedSkinnedMaterial()
/// @param transforms  Array of count model matrices (one per instance)
/// @param anims       Array of count AnimationInstance pointers (one per instance)
/// @param count       Number of instances (capped at 256 internally)
void DrawSkinnedInstanced(MeshHandle mesh, const Material& mat,
                          const Mat4* transforms,
                          const AnimationInstance* const* anims,
                          uint32_t count);

/// Draw skinned instanced with vector containers (Lua-friendly).
void DrawSkinnedInstanced(MeshHandle mesh, const Material& mat,
                          const std::vector<Mat4>& transforms,
                          const std::vector<AnimationInstance*>& anims);

/// Draw skinned instanced meshes into shadow map (depth-only).
/// Same bone-packing as DrawSkinnedInstanced but uses InstancedShadowDepth shader.
void DrawSkinnedInstancedShadow(MeshHandle mesh,
                                const Mat4* transforms,
                                const AnimationInstance* const* anims,
                                uint32_t count);

/// Draw skinned instanced shadow with vector containers (Lua-friendly).
void DrawSkinnedInstancedShadow(MeshHandle mesh,
                                const std::vector<Mat4>& transforms,
                                const std::vector<AnimationInstance*>& anims);

/// Draw N static (non-skinned) instances in a single GPU draw call.
/// Use with a material from CreateStaticInstancedMaterial().
/// @param mesh        GPU mesh handle (must be a non-skinned mesh)
/// @param mat         Material from CreateStaticInstancedMaterial()
/// @param transforms  Array of count model matrices (one per instance)
/// @param count       Number of instances (capped at 4096 internally)
void DrawStaticInstanced(MeshHandle mesh, const Material& mat,
                         const Mat4* transforms, uint32_t count);

/// Draw static instanced with vector container (Lua-friendly).
void DrawStaticInstanced(MeshHandle mesh, const Material& mat,
                         const std::vector<Mat4>& transforms);

/// Draw static instanced meshes into shadow map (depth-only pass).
/// Uses built-in StaticInstancedShadowDepth shader by default.
///
/// @param mesh       GPU mesh handle
/// @param transforms Array of count model matrices (one per instance)
/// @param count      Number of instances (capped at 4096 internally)
void DrawStaticInstancedShadow(MeshHandle mesh,
                               const Mat4* transforms,
                               uint32_t count);

/// Draw static instanced meshes into shadow map with custom material.
/// Advanced use case: user-provided depth shader (e.g., alpha-test shadows).
///
/// @param mesh       GPU mesh handle
/// @param shadowMat  Material with custom depth shader (or use default)
/// @param transforms Array of count model matrices
/// @param count      Number of instances
void DrawStaticInstancedShadow(MeshHandle mesh, const Material& shadowMat,
                               const Mat4* transforms,
                               uint32_t count);

/// Draw static instanced shadow with vector container (Lua-friendly).
void DrawStaticInstancedShadow(MeshHandle mesh,
                               const std::vector<Mat4>& transforms);
void DrawStaticInstancedShadow(MeshHandle mesh, const Material& shadowMat,
                               const std::vector<Mat4>& transforms);

// =========================================================================
//  2D Draw
// =========================================================================

/// Draw a textured sprite.
/// @param shader  Optional custom shader override (default = Sprite2D builtin)
void DrawSprite(TexHandle tex, const Rect& dst,
                const Rect& src = {0, 0, 1, 1},
                Color tint = Colors::White,
                float rotation = 0.0f,
                ShaderHandle shader = {});

/// Draw a solid-color rectangle.
void DrawRect(const Rect& rect, Color color);

/// Draw a solid-color filled circle.
void DrawCircle(Vec2 center, float radius, Color color, int segments = 32);

/// Draw a line segment with width.
void DrawLine(Vec2 from, Vec2 to, float width, Color color);

/// Draw a triangle.
void DrawTriangle(Vec2 a, Vec2 b, Vec2 c, Color color);

/// Draw a depth texture as grayscale visualization.
void DrawDepthDebug(TexHandle depthTex, const Rect& dst);

// =========================================================================
//  GPU Resource Creation (convenience wrappers over Engine::get().gpu())
// =========================================================================

/// Create a static GPU mesh from MeshData.
MeshHandle CreateMesh(const MeshData& data);

/// Create a dynamic mesh for batched 2D/VG geometry.
MeshHandle CreateDynamicMesh(const VertexLayout& layout, uint32_t maxVerts,
                              uint32_t maxIdx = 0, bool use32bit = false);

/// Create a texture from TextureData.
TexHandle CreateTexture(const TextureData& data);

/// Create a texture with explicit parameters.
TexHandle CreateTexture(const TexDesc& desc);

/// Create a texture with simple parameters.
TexHandle CreateTexture(int w, int h, Fmt fmt = Fmt::RGBA8,
                         const void* pixels = nullptr);

/// Create a shader program from a ShaderDesc.
ShaderHandle CreateShader(const ShaderDesc& desc);

/// Create an off-screen render target.
RTHandle CreateRT(int w, int h, Fmt colorFmt = Fmt::RGBA8,
                   Fmt depthFmt = Fmt::D24S8);

/// Create a render target from a descriptor.
RTHandle CreateRT(const RTDesc& desc);

void DestroyMesh(MeshHandle h);
void DestroyTexture(TexHandle h);
void DestroyShader(ShaderHandle h);
void DestroyRT(RTHandle h);

/// Get the color texture handle of a render target (for debug/blit).
TexHandle GetRTColorTexture(RTHandle rt);

/// Assemble (or retrieve cached) Uber Shader for the given variant key.
ShaderHandle AssembleShader(const VariantKey& key);

/// Get the 1×1 white texture.
TexHandle GetWhiteTexture();

// =========================================================================
//  Material helpers
// =========================================================================

/// Create a material with a custom shader (no default uniforms).
Material CreateMaterial(ShaderHandle shader);

/// Create an Opaque3D (Blinn-Phong PBR-lite) material.
Material CreatePBRMaterial(TexHandle albedo = {});

/// Create a SkinnedMesh material (same Blinn-Phong lighting as Opaque3D).
Material CreateSkinnedMaterial(TexHandle albedo = {});

/// Create a SkinnedMeshNormal material (SkinnedMesh + tangent-space normal map).
/// Requires mesh with tangent attribute (VertexSem::Tangent, location 4).
Material CreateSkinnedNormalMaterial(TexHandle albedo = {}, TexHandle normalMap = {});

/// Create an InstancedMesh material for GPU-instanced skinned rendering.
/// Pass to DrawSkinnedInstanced every frame.
Material CreateInstancedSkinnedMaterial(TexHandle albedo = {});

/// Create an InstancedMeshNormal material (instanced + normal map).
/// Requires mesh with tangent attribute.
Material CreateInstancedSkinnedNormalMaterial(TexHandle albedo = {}, TexHandle normalMap = {});

/// Create a StaticInstanced material for GPU-instanced non-skinned meshes.
/// Pass to DrawStaticInstanced every frame.
Material CreateStaticInstancedMaterial(TexHandle albedo = {});

/// Create a Sprite2D material.
Material CreateSpriteMaterial(TexHandle texture = {});

/// Create a FlatColor material (2D VG paths / debug wireframes, no texture).
Material CreateFlatColorMaterial();

// =========================================================================
//  Material Handle storage (Lua-friendly)
//
//  Materials can be used as value types (CreateXxxMaterial → Draw) or
//  stored by handle (CreateXxxMaterial → StoreMaterial → Draw by handle).
//  Handle-based materials are safer for Lua: no lifetime concerns.
// =========================================================================

/// Store a Material value and get a handle for later reference.
MaterialHandle StoreMaterial(const Material& mat);

/// Get a material by handle. Returns nullptr if invalid.
const Material* GetMaterial(MaterialHandle h);

/// Update a stored material's data.
void UpdateMaterial(MaterialHandle h, const Material& mat);

/// Destroy a stored material.
void DestroyMaterial(MaterialHandle h);

/// Set a texture on a stored material (by texture unit index).
void SetMaterialTexture(MaterialHandle h, uint8_t unit, TexHandle tex);

/// Set the base color uniform on a stored material.
void SetMaterialBaseColor(MaterialHandle h, const Vec4& color);

/// Draw a mesh with a material handle (resolves material internally).
void Draw(MeshHandle mesh, MaterialHandle mat, const Mat4& transform);

// =========================================================================
//  Resource system (CPU-side async loading)
// =========================================================================

/// Get the resource system reference (for advanced tools like ModelLoader).
/// Advanced: prefer Acquire*() functions for Lua-friendly usage.
ResourceSystem& GetResourceSystem();

template<typename T>
using ResPtr = ResRef<T>;

ResPtr<MeshData>      AcquireMesh(std::string_view path,
                                   std::function<void(const LoadResult<MeshData>&)> cb = {});
ResPtr<SkeletonData>  AcquireSkeleton(std::string_view path,
                                       std::function<void(const LoadResult<SkeletonData>&)> cb = {});
ResPtr<AnimationData> AcquireAnimation(std::string_view path,
                                        std::function<void(const LoadResult<AnimationData>&)> cb = {});
ResPtr<TextureData>   AcquireTexture(std::string_view path,
                                      std::function<void(const LoadResult<TextureData>&)> cb = {});

/// Lua-friendly resource loading: simple void callback on completion.
/// The callback fires after ProcessResources() on the main thread.
/// For GPU resources (mesh, texture), the handle is ready to use immediately.
/// For CPU resources (skeleton, animation), the shared_ptr is ready to use.
void LoadMesh(std::string_view path, std::function<void(MeshHandle)> cb);
void LoadSkeleton(std::string_view path, std::function<void(std::shared_ptr<SkeletonData>)> cb);
void LoadAnimation(std::string_view path, std::function<void(std::shared_ptr<AnimationData>)> cb);
void LoadTexture(std::string_view path, std::function<void(TexHandle)> cb);

/// Process pending resource loads. Called automatically inside EndFrame(),
/// but can be called manually for eager processing.
void ProcessResources();

// =========================================================================
//  Debug / Stats
// =========================================================================

/// Get the last frame's rendering statistics.
const FrameStats& GetFrameStats();

/// Print debug info (resources, draw calls) to the log.
void PrintDebugInfo();

} // namespace spt3d