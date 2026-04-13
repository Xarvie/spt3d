// spt3d/src/render/Renderer.cpp — Frame orchestrator implementation (v2)
// [THREAD: main]
//
// v2 changes:
//   - Flush loop iterates sorted SortEntry indices (DrawItems never move)
//   - Uniform upload reads from compact UniformBlock byte stream
//   - 2D batch items enter DrawList as normal items (sorted together)
//   - Per-pass uniforms (viewProj, cameraPos) uploaded once per pass

#include "Renderer.h"
#include "GPUDevice.h"
#include "DrawItem.h"
#include "Material.h"
#include "RenderPass.h"
#include "ShaderDesc.h"
#include "VertexLayout.h"
#include "BatchBuilder.h"
#include "InstanceManager.h"
#include "VariantKey.h"
#include "UBOLayouts.h"
#include "Skybox.h"
#include "ParticleManager.h"
#include "ShaderAssembler.h"
#include "PostFXShaderAssembler.h"
#include "../Types.h"
#include "../Handle.h"
#include "../animation/AnimationInstance.h"
#include "../animation/AnimationBlender.h"

#include <iostream>
#include <array>
#include <unordered_map>

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>

namespace spt3d {

// Shared shadow depth render states for Pipeline factory methods.
const RenderState Pipeline::kShadowStateBack = {
    BlendMode::Disabled,
    CullFace::Back,
    DepthFunc::Less,
    true, true, false, 1.0f
};

const RenderState Pipeline::kShadowStateFront = {
    BlendMode::Disabled,
    CullFace::Front,
    DepthFunc::Less,
    true, true, false, 1.0f
};

// =========================================================================
//  2D batch vertex (matches VertexLayout::UI: pos + uv + color)
// =========================================================================

struct BatchVertex {
    Vec3 pos;
    Vec2 uv;
    Vec4 color;
};

static_assert(sizeof(BatchVertex) == 36, "BatchVertex must be 36 bytes");

// =========================================================================
//  2D batch command — describes one range in the batch mesh
// =========================================================================

struct BatchCmd {
    TexHandle    texture;
    ShaderHandle shaderOverride;
    uint32_t     indexOffset  = 0;
    uint32_t     indexCount   = 0;
    BlendMode    blend        = BlendMode::Alpha;
    uint8_t      renderQueue  = RenderQueue::Overlay;
    uint8_t      passIndex    = 0;
};

// =========================================================================
//  Renderer::Impl
// =========================================================================

struct Renderer::Impl {
    GPUDevice*     gpu = nullptr;
    RendererConfig config;
    bool           initialized = false;

    // Frame state
    int        frameW = 0;
    int        frameH = 0;
    FrameStats lastStats;

    // Pipeline
    Pipeline   pipeline;
    Camera3D   mainCamera3D;
    Camera2D   mainCamera2D;
    bool       useCamera3D = true;

    // Skybox (optional — drawn automatically at the start of the main geometry pass)
    Skybox*    skybox = nullptr;

    // Particles (optional — drawn automatically at the end of the main geometry pass)
    ParticleManager* particles = nullptr;

    // Draw list
    DrawList   drawList;

    // 2D batch system — ring buffer to prevent VBO overwrite when
    // multiple flushes occur in one frame (each flush produces DrawItems
    // that reference a specific mesh; they must remain valid until draw).
    static constexpr uint8_t kBatchRingSize = 4;
    MeshHandle               batchMeshes[kBatchRingSize] = {};
    uint8_t                  batchMeshSlot = 0;
    std::vector<BatchVertex>  batchVertices;
    std::vector<uint16_t>     batchIndices;
    std::vector<BatchCmd>     batchCmds;
    uint32_t                  batchVertexCount = 0;
    uint32_t                  batchIndexCount  = 0;

    // Built-in shader handles (cached)
    ShaderHandle spriteShader;
    ShaderHandle flatColorShader;      // merged from former VG + DebugColor
    ShaderHandle pbrShader;            // Opaque3D
    ShaderHandle skinnedShader;        // SkinnedMesh
    ShaderHandle skinnedNormalShader;  // SkinnedMeshNormal
    ShaderHandle shadowDepthShader;
    ShaderHandle instancedMeshShader;
    ShaderHandle instancedMeshNormalShader;
    ShaderHandle depthVisualizeShader;
    ShaderHandle instancedShadowDepthShader;
    ShaderHandle staticInstancedShadowDepthShader;
    ShaderHandle staticInstancedShader;

    // UBO buffers for Uber Shader system (v2)
    UBOHandle uboFrame;
    UBOHandle uboMaterial;
    UBOHandle uboSkinning;

    // CPU-side UBO data mirrors (written to GPU via updateUBO each frame)
    FrameData    cpuFrameData{};

    // [fix] Configurable pass index for 2D draw helpers.
    uint8_t default2DPassIndex = 0;

    // Shadow mapping state (per-frame, set via SetShadowMap).
    TexHandle activeShadowRT;
    Mat4     activeLightVP;
    Vec3     activeLightDir     = Vec3(0.0f, -1.0f, 0.0f);
    Vec3     activeLightColor   = Vec3(1.0f);
    Vec3     activeAmbient      = Vec3(0.4f, 0.38f, 0.35f);  // bright daylight default
    float    activeShadowBias = 0.00001f;
    float    activeShadowNormalBias = 0.0f;

    // CSM state
    bool                csmEnabled = false;
    CascadeShadowMap    csm;
    RTHandle            csmAtlasRT;
    bool                csmAtlasCreated = false;

    // PostFX state (Phase 1: Blit passthrough infrastructure)
    PostFXStack         postfxStack;
    RTPool              rtPool;
    RTHandle            sceneRT;
    int                 sceneRTW = 0;
    int                 sceneRTH = 0;
    Fmt                 sceneRTFmt = Fmt::RGBA8;
    bool                hasPostFXPass = false;

    SlotMap<Material>   materialSlots;
    MaterialHandleAlloc materialHandleAlloc;

    // Maximum bone count matching SkinningData UBO (192 mat4 = 12288 bytes).
    // UBO min guarantee is 16384 bytes (WebGL2 / GLES 3.0), so 192 is safe.
    static constexpr uint32_t kMaxSkinBones = 192;

    // Cached uniform locations indexed by UniformSemantic.
    // Populated at init() from each shader's GlShader::UniformInfo::semantic.
    struct ShaderMeta {
        std::array<uint16_t, (size_t)UniformSemantic::Count> loc = {};
        void fill(uint16_t v = UINT16_MAX) { loc.fill(v); }

        uint16_t get(UniformSemantic s) const { return loc[(size_t)s]; }
        bool has(UniformSemantic s) const { return loc[(size_t)s] != UINT16_MAX; }
    };

    std::unordered_map<uint32_t, ShaderMeta> shaderMeta;  // key = handle.value

    // Subsystems: BatchBuilder (auto-batching) and InstanceManager (instanced rendering)
    std::unique_ptr<BatchBuilder>     batchBuilder;
    std::unique_ptr<InstanceManager>  instanceMgr;

    // -----------------------------------------------------------------
    //  Init / shutdown
    // -----------------------------------------------------------------

    bool init(GPUDevice* g, const RendererConfig& cfg) {
        gpu = g;
        config = cfg;

        Log(LogLvl::Info, "[Renderer] Initializing...");

        drawList.reserve(cfg.maxDrawItems);

        uint32_t maxVerts = cfg.maxBatchQuads * 4;
        uint32_t maxIdx   = cfg.maxBatchQuads * 6;
        batchVertices.reserve(maxVerts);
        batchIndices.reserve(maxIdx);
        batchCmds.reserve(256);

        auto layout = VertexLayout::UI();
        for (uint8_t i = 0; i < kBatchRingSize; ++i) {
            batchMeshes[i] = gpu->createDynamicMesh(layout, maxVerts, maxIdx, false);
            if (!batchMeshes[i].Valid()) {
                Log(LogLvl::Error, "[Renderer] Failed to create batch mesh[%d]", (int)i);
                return false;
            }
        }
        Log(LogLvl::Info, "[Renderer] Batch mesh created");

        Log(LogLvl::Info, "[Renderer] Loading built-in shaders...");
        spriteShader              = ShaderAssembler::assemble(gpu, VariantPresets::Sprite);
        flatColorShader           = ShaderAssembler::assemble(gpu, VariantPresets::FlatColorVariant);
        pbrShader                 = ShaderAssembler::assemble(gpu, VariantPresets::OpaqueLit);
        skinnedShader             = ShaderAssembler::assemble(gpu, VariantPresets::SkinnedLit);
        skinnedNormalShader       = ShaderAssembler::assemble(gpu, VariantPresets::SkinnedLitNormal);
        shadowDepthShader         = ShaderAssembler::assemble(gpu, VariantPresets::StaticDepth);
        instancedMeshShader       = ShaderAssembler::assemble(gpu, VariantPresets::SkinnedInstancedLit);
        instancedMeshNormalShader = ShaderAssembler::assemble(gpu, VariantPresets::SkinnedInstancedLitNormal);
        {
            ShaderDesc desc;
            desc.name = "DepthVisualize";
            desc.vertexSource =
                "#version 300 es\n"
                "precision highp float;\n"
                "layout(location = 0) in vec3 a_position;\n"
                "layout(location = 2) in vec2 a_uv0;\n"
                "out vec2 v_uv;\n"
                "uniform mat4 u_viewProj;\n"
                "uniform mat4 u_model;\n"
                "void main() {\n"
                "    v_uv = a_uv0;\n"
                "    gl_Position = u_viewProj * u_model * vec4(a_position, 1.0);\n"
                "}\n";
            desc.fragmentSource =
                "#version 300 es\n"
                "precision highp float;\n"
                "precision highp sampler2D;\n"
                "in vec2 v_uv;\n"
                "uniform sampler2D u_albedo;\n"
                "out vec4 fragColor;\n"
                "void main() {\n"
                "    float d = texture(u_albedo, v_uv).r;\n"
                "    fragColor = vec4(vec3(d), 1.0);\n"
                "}\n";
            desc.uniforms.push_back({"u_viewProj", UniformType::Mat4});
            desc.uniforms.push_back({"u_model", UniformType::Mat4});
            desc.uniforms.push_back({"u_albedo", UniformType::Sampler2D});
            depthVisualizeShader = gpu->createShader(desc);
        }
        instancedShadowDepthShader = ShaderAssembler::assemble(gpu, VariantPresets::InstancedShadowDepth);
        staticInstancedShadowDepthShader = ShaderAssembler::assemble(gpu, VariantPresets::StaticInstancedShadowDepth);
        staticInstancedShader      = ShaderAssembler::assemble(gpu, VariantPresets::StaticInstancedLit);
        Log(LogLvl::Info, "[Renderer] Built-in shaders loaded (via ShaderAssembler)");

        // Create UBO buffers for Uber Shader system
        uboFrame    = gpu->createUBO(sizeof(FrameData));
        uboMaterial = gpu->createUBO(sizeof(MaterialData));
        uboSkinning = gpu->createUBO(sizeof(SkinningData));
        if (!uboFrame.Valid() || !uboMaterial.Valid() || !uboSkinning.Valid()) {
            Log(LogLvl::Error, "[Renderer] Failed to create UBO buffers");
            return false;
        }
        Log(LogLvl::Info, "[Renderer] UBO buffers created (Frame=%uB, Material=%uB, Skin=%uB)",
            sizeof(FrameData), sizeof(MaterialData), sizeof(SkinningData));

        pipeline = Pipeline::Simple(cfg.defaultClearColor);
        hasPostFXPass = false;

        // Initialize subsystems: BatchBuilder (CPU-only, no GPU init needed) and InstanceManager (GPU resources)
        batchBuilder = std::make_unique<BatchBuilder>();
        Log(LogLvl::Info, "[Renderer] BatchBuilder created");

        instanceMgr = std::make_unique<InstanceManager>();
        if (!instanceMgr->init(gpu)) {
            Log(LogLvl::Error, "[Renderer] Failed to initialize InstanceManager");
            instanceMgr.reset();      // 释放已分配的InstanceManager
            batchBuilder.reset();     // 释放已分配的BatchBuilder
            return false;
        }
        Log(LogLvl::Info, "[Renderer] InstanceManager initialized");

        // Initialize PostFX subsystem (Phase 1: Blit passthrough)
        rtPool.init(gpu);
        postfxStack.init(gpu, &rtPool);
        Log(LogLvl::Info, "[Renderer] PostFX subsystem initialized");

        initialized = true;
        Log(LogLvl::Info, "[Renderer] Initialized successfully");
        return true;
    }

    void shutdown() {
        if (!initialized) return;

        // Destroy PostFX resources
        postfxStack.shutdown();
        rtPool.shutdown();

        if (sceneRT.Valid()) {
            gpu->destroyRT(sceneRT);
            sceneRT = kNullRT;
        }
        sceneRTW = 0;
        sceneRTH = 0;

        // Destroy UBO buffers
        if (uboFrame.Valid())    gpu->destroyUBO(uboFrame);
        if (uboMaterial.Valid()) gpu->destroyUBO(uboMaterial);
        if (uboSkinning.Valid()) gpu->destroyUBO(uboSkinning);
        uboFrame = uboMaterial = uboSkinning = kNullUBO;

        // Clear ShaderAssembler cache
        ShaderAssembler::clearCache();

        for (uint8_t i = 0; i < kBatchRingSize; ++i) {
            if (batchMeshes[i].Valid()) gpu->destroyMesh(batchMeshes[i]);
            batchMeshes[i] = kNullMesh;
        }
        batchMeshSlot = 0;

        // Shutdown subsystems
        if (batchBuilder) {
            batchBuilder.reset();  // CPU-only, no GPU cleanup needed
        }
        if (instanceMgr) {
            instanceMgr->shutdown();
            instanceMgr.reset();
        }

        drawList.reset();
        batchVertices.clear();
        batchIndices.clear();
        batchCmds.clear();

        spriteShader              = kNullShader;
        flatColorShader           = kNullShader;
        pbrShader                 = kNullShader;
        skinnedShader             = kNullShader;
        skinnedNormalShader       = kNullShader;
        shadowDepthShader         = kNullShader;
        instancedMeshShader       = kNullShader;
        instancedMeshNormalShader = kNullShader;
        depthVisualizeShader      = kNullShader;
        instancedShadowDepthShader = kNullShader;
        staticInstancedShadowDepthShader = kNullShader;
        staticInstancedShader      = kNullShader;
        gpu = nullptr;
        initialized = false;
    }

    // -----------------------------------------------------------------
    //  2D batch geometry accumulation
    //
    //  pushQuad/pushTriFan accumulate raw vertices. flushBatchToDrawList
    //  uploads them to the dynamic mesh once, then creates one DrawItem
    //  per BatchCmd. These items enter the DrawList and get sorted
    //  together with 3D items — no special-case merge at push time.
    // -----------------------------------------------------------------

    void beginBatch() {
        batchVertices.clear();
        batchIndices.clear();
        batchCmds.clear();
        batchVertexCount = 0;
        batchIndexCount  = 0;
        batchMeshSlot    = 0;
    }

    bool pushQuad(Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3,
                  Vec2 uv0, Vec2 uv1, Vec2 uv2, Vec2 uv3,
                  Vec4 color, TexHandle tex, BlendMode blend,
                  uint8_t queue, uint8_t passIdx,
                  ShaderHandle shader = {}) {

        if (batchVertexCount + 4 > config.maxBatchQuads * 4 ||
            batchIndexCount + 6 > config.maxBatchQuads * 6 ||
            batchVertexCount + 4 > 65535) {
            flushBatchToDrawList();
            beginBatch();
        }

        bool canMerge = !batchCmds.empty();
        if (canMerge) {
            auto& last = batchCmds.back();
            canMerge = (last.texture == tex &&
                        last.shaderOverride.value == shader.value &&
                        last.blend == blend &&
                        last.renderQueue == queue &&
                        last.passIndex == passIdx);
        }

        uint32_t baseVert = batchVertexCount;

        batchVertices.push_back({Vec3(p0, 0.0f), uv0, color});
        batchVertices.push_back({Vec3(p1, 0.0f), uv1, color});
        batchVertices.push_back({Vec3(p2, 0.0f), uv2, color});
        batchVertices.push_back({Vec3(p3, 0.0f), uv3, color});

        uint16_t base = static_cast<uint16_t>(baseVert);
        batchIndices.push_back(base + 0);
        batchIndices.push_back(base + 1);
        batchIndices.push_back(base + 2);
        batchIndices.push_back(base + 0);
        batchIndices.push_back(base + 2);
        batchIndices.push_back(base + 3);

        if (canMerge) {
            batchCmds.back().indexCount += 6;
        } else {
            BatchCmd cmd;
            cmd.texture        = tex;
            cmd.shaderOverride  = shader;
            cmd.indexOffset     = batchIndexCount;
            cmd.indexCount      = 6;
            cmd.blend           = blend;
            cmd.renderQueue     = queue;
            cmd.passIndex       = passIdx;
            batchCmds.push_back(cmd);
        }

        batchVertexCount += 4;
        batchIndexCount  += 6;
        return true;
    }

    bool pushTriFan(Vec2 center, float radius, Vec4 color, int segments,
                    TexHandle tex, BlendMode blend, uint8_t queue, uint8_t passIdx) {
        if (segments < 3) segments = 3;

        uint32_t vertCount = static_cast<uint32_t>(segments) + 2;
        uint32_t idxCount  = static_cast<uint32_t>(segments) * 3;

        if (batchVertexCount + vertCount > config.maxBatchQuads * 4 ||
            batchIndexCount + idxCount > config.maxBatchQuads * 6 ||
            batchVertexCount + vertCount > 65535) {
            flushBatchToDrawList();
            beginBatch();
        }

        uint32_t baseVert = batchVertexCount;
        uint16_t base = static_cast<uint16_t>(baseVert);

        batchVertices.push_back({Vec3(center, 0.0f), Vec2(0.5f), color});

        float angleStep = 6.28318530718f / static_cast<float>(segments);
        for (int i = 0; i <= segments; ++i) {
            float a = angleStep * static_cast<float>(i);
            float cx = center.x + std::cos(a) * radius;
            float cy = center.y + std::sin(a) * radius;
            float u = std::cos(a) * 0.5f + 0.5f;
            float v = std::sin(a) * 0.5f + 0.5f;
            batchVertices.push_back({Vec3(cx, cy, 0.0f), Vec2(u, v), color});
        }

        for (int i = 0; i < segments; ++i) {
            batchIndices.push_back(base);
            batchIndices.push_back(base + 1 + i);
            batchIndices.push_back(base + 2 + i);
        }

        // [fix #7] Adjacent merge for tri-fan
        bool canMerge = !batchCmds.empty();
        if (canMerge) {
            auto& last = batchCmds.back();
            canMerge = (last.texture == tex && last.blend == blend &&
                        last.renderQueue == queue && last.passIndex == passIdx);
        }

        if (canMerge) {
            batchCmds.back().indexCount += idxCount;
        } else {
            BatchCmd cmd;
            cmd.texture     = tex;
            cmd.indexOffset  = batchIndexCount;
            cmd.indexCount   = idxCount;
            cmd.blend        = blend;
            cmd.renderQueue  = queue;
            cmd.passIndex    = passIdx;
            batchCmds.push_back(cmd);
        }

        batchVertexCount += vertCount;
        batchIndexCount  += idxCount;
        return true;
    }

    /// Upload all 2D batch geometry to GPU and emit DrawItems.
    /// Each BatchCmd becomes one DrawItem with its own sort key,
    /// so the DrawList's sort will group same-texture items together.
    void flushBatchToDrawList() {
        if (batchVertexCount == 0 || batchCmds.empty()) return;

        MeshHandle mesh = batchMeshes[batchMeshSlot % kBatchRingSize];
        batchMeshSlot++;

        gpu->updateDynamicMesh(mesh,
                               batchVertices.data(), batchVertexCount,
                               batchIndices.data(), batchIndexCount);

        for (const auto& cmd : batchCmds) {
            DrawItem item;
            item.mesh = mesh;

            bool hasTex = cmd.texture.Valid();
            ShaderHandle shader = cmd.shaderOverride.Valid()
                ? cmd.shaderOverride
                : (hasTex ? spriteShader : flatColorShader);

            item.material.shader      = shader;
            item.material.renderQueue = cmd.renderQueue;
            item.material.passIndex   = cmd.passIndex;
            item.material.state.blend       = cmd.blend;
            item.material.state.cull        = CullFace::None;
            item.material.state.depth_test  = false;
            item.material.state.depth_write = false;

            if (!cmd.shaderOverride.Valid()) {
                item.material.data.baseColor = Vec4(1.0f);
            }

            if (hasTex) {
                item.material.textures[0] = cmd.texture;
            } else {
                item.material.textures[0] = gpu->getWhiteTexture();
            }

            item.transform  = Mat4(1.0f);
            item.indexOffset = cmd.indexOffset;
            item.indexCount  = cmd.indexCount;

            drawList.add(std::move(item));
        }
    }

    /// Flush a single pass using pre-built batches (auto-batching path).
    void flushOnePassBatched(const RenderPass& pass, float aspect, const BatchBuilder::BatchResult& batchResult, RTHandle overrideTarget = {}) {
        RTHandle resolvedTarget = overrideTarget.Valid() ? overrideTarget : pass.target;
        PassContext ctx = setupPassContext(pass, aspect, overrideTarget);

        // [CSM fix] 判断是否为CSM shadow pass，获取需要循环的级联次数
        int cascadeCount = (pass.isCSMShadowPass && csmEnabled) ? csm.cascadeCount() : 1;

        bindAllUBOs();

        // Draw skybox at the start of the main 3D geometry pass (after UBOs are
        // bound so skybox can use FrameData UBO, before any geometry items).
        if (skybox && pass.type == RenderPass::Type::Geometry && !pass.isCSMShadowPass) {
            uploadFrameUBO(ctx.viewProj, ctx.cameraPos);
            skybox->draw(ctx.viewProj, ctx.cameraPos);
        }

        // [CSM fix] 包裹级联循环 - 每个级联使用不同的viewport和lightVP
        for (int cascadeIdx = 0; cascadeIdx < cascadeCount; ++cascadeIdx) {
            if (pass.isCSMShadowPass && csmEnabled) {
                const auto& cascade = csm.cascade(cascadeIdx);
                // 将视口设置为当前级联在Atlas中的区域
                gpu->setViewport(cascade.vpX, cascade.vpY, cascade.vpW, cascade.vpH);
                gpu->setScissor(cascade.vpX, cascade.vpY, cascade.vpW, cascade.vpH);
                // 覆盖viewProj为当前级联的灯光矩阵
                ctx.viewProj = cascade.lightVP;
            } else {
                // [CSM fix] 非阴影Pass：恢复全屏视口！防止状态泄漏
                // 使用当前pass的target尺寸或屏幕尺寸
                int vpW = frameW, vpH = frameH;
                if (resolvedTarget.Valid()) {
                    auto [w, h] = gpu->getRTSize(resolvedTarget);
                    vpW = w; vpH = h;
                }
                gpu->setViewport(0, 0, vpW, vpH);
                gpu->setScissor(0, 0, 0, 0);  // 禁用scissor
            }

            // 提交到UBO（阴影Pass中这会将u_viewProj更新为当前的lightVP）
            uploadFrameUBO(ctx.viewProj, ctx.cameraPos);

            ShaderHandle   lastShader;
            const Material* lastMaterial  = nullptr;
            const MaterialData* lastMaterialData = nullptr;

            uint32_t batchDrawCount = 0;
            for (uint32_t bi = 0; bi < batchResult.batchCount; ++bi) {
                const Batch& batch = batchResult.batches[bi];

                // [fix #3] drawItemStart stores sorted array index, NOT DrawItem index.
                // Must use sortedItem() to get the correct DrawItem from sorted order.
                const DrawItem& repItem = drawList.sortedItem(batch.drawItemStart);
                const Material& mat = repItem.material;
                if (mat.passIndex != pass.index) continue;
                uint8_t q = mat.renderQueue;
                if (q < pass.minQueue || q > pass.maxQueue) continue;

                batchDrawCount++;

                if (pass.stateOverride) {
                    gpu->applyState(*pass.stateOverride);
                } else {
                    gpu->applyState(mat.state);
                }

                if (mat.shader != lastShader || &mat != lastMaterial) {
                    gpu->bindShader(mat.shader);
                    uploadPerPassUniforms(mat.shader, ctx.viewProj, ctx.cameraPos);
                    uploadMaterialUniforms(mat);

                    for (int i = 0; i < 8; ++i) {
                        TexHandle t = mat.textures[i];
                        if (!t.Valid()) t = gpu->getWhiteTexture();
                        gpu->bindTexture(static_cast<uint8_t>(i), t);
                    }
                    if (activeShadowRT.Valid()) {
                        const auto& sm = ensureShaderMeta(mat.shader);
                        if (sm.has(UniformSemantic::ShadowMap)) {
                            gpu->bindTexture(5, activeShadowRT);
                            gpu->setUniform(sm.get(UniformSemantic::ShadowMap), 5);
                        }
                    }

                    lastShader = mat.shader;
                    lastMaterial = &mat;
                    lastMaterialData = &mat.data;

                    uploadMaterialUBO(mat);
                }

                if (batch.instanceCount > 0 && instanceMgr) {
                    MeshHandle mesh = repItem.mesh;

                    uint32_t instanceVBO = instanceMgr->getGlobalInstanceVBO();
                    uint32_t instanceOffset = batch.instanceOffset;
                    gpu->drawInstanced(mesh, batch.instanceCount, 0, 0,
                                       instanceVBO, instanceOffset,
                                       instanceMgr->instanceLayout());
                } else {
                    MeshHandle mesh = repItem.mesh;
                    uploadPerInstanceUniforms(repItem);
                    gpu->draw(mesh, 0, 0);
                }
            }
        } // end cascade loop

        // Reset scissor after CSM passes
        if (pass.isCSMShadowPass && csmEnabled) {
            gpu->setScissor(0, 0, 0, 0);
        }

        // Draw particles at the end of the main 3D geometry pass (after geometry
        // items, before onPassEnd). FrameData UBO is already bound and uploaded.
        if (particles && pass.type == RenderPass::Type::Geometry && !pass.isCSMShadowPass) {
            Mat4 view = glm::mat4(1.0f);
            if (pass.camera3D) {
                view = ViewMat(*pass.camera3D);
            } else if (useCamera3D) {
                view = ViewMat(mainCamera3D);
            }
            particles->render(view);
        }

        if (pass.onPassEnd) pass.onPassEnd(gpu, pass);
    }

    /// Resolve the camera for a pass and compute sort keys accordingly.
    /// PostFX passes are skipped (they have no draw items to sort).
    void computeSortKeysForPass(const RenderPass& pass, float aspect) {
        if (pass.type == RenderPass::Type::PostFX) return;

        if (pass.camera3D) {
            Vec3 forward = glm::normalize(pass.camera3D->target - pass.camera3D->position);
            drawList.computeSortKeysForPass(
                pass.index, pass.camera3D->position, forward,
                pass.camera3D->near_clip, pass.camera3D->far_clip,
                pass.minQueue, pass.maxQueue);
        } else if (pass.camera2D) {
            drawList.computeSortKeysForPass2D(pass.index);
        } else if (!pass.isFullscreen()) {
            if (useCamera3D) {
                Vec3 forward = glm::normalize(mainCamera3D.target - mainCamera3D.position);
                drawList.computeSortKeysForPass(
                    pass.index, mainCamera3D.position, forward,
                    mainCamera3D.near_clip, mainCamera3D.far_clip,
                    pass.minQueue, pass.maxQueue);
            } else {
                drawList.computeSortKeysForPass2D(pass.index);
            }
        } else {
            drawList.computeSortKeysForPass2D(pass.index);
        }
    }

    void flushOnePass(const RenderPass& pass, float aspect, RTHandle overrideTarget = {}) {
        PassContext ctx = setupPassContext(pass, aspect, overrideTarget);

        // [CSM fix] 判断是否为CSM shadow pass，获取需要循环的级联次数
        int cascadeCount = (pass.isCSMShadowPass && csmEnabled) ? csm.cascadeCount() : 1;

        bindAllUBOs();

        // Draw skybox at the start of the main 3D geometry pass (after UBOs are
        // bound so skybox can use FrameData UBO, before any geometry items).
        if (skybox && pass.type == RenderPass::Type::Geometry && !pass.isCSMShadowPass) {
            uploadFrameUBO(ctx.viewProj, ctx.cameraPos);
            skybox->draw(ctx.viewProj, ctx.cameraPos);
        }

        // [CSM fix] 包裹级联循环 - 每个级联使用不同的viewport和lightVP
        for (int cascadeIdx = 0; cascadeIdx < cascadeCount; ++cascadeIdx) {
            if (pass.isCSMShadowPass && csmEnabled) {
                const auto& cascade = csm.cascade(cascadeIdx);
                // 将视口设置为当前级联在Atlas中的区域
                gpu->setViewport(cascade.vpX, cascade.vpY, cascade.vpW, cascade.vpH);
                gpu->setScissor(cascade.vpX, cascade.vpY, cascade.vpW, cascade.vpH);
                // 覆盖viewProj为当前级联的灯光矩阵
                ctx.viewProj = cascade.lightVP;
            }

            // 提交到UBO（阴影Pass中这会将u_viewProj更新为当前的lightVP）
            uploadFrameUBO(ctx.viewProj, ctx.cameraPos);

            // --- Flush sorted DrawItems ---
            ShaderHandle   lastShader;
            const Material* lastMaterial  = nullptr;
            const MaterialData* lastMaterialData = nullptr;

            uint32_t sortedN = drawList.sortedCount();
            uint32_t passDrawCount = 0;
            Log(LogLvl::Debug, "[flushOnePass] pass[%d] '%s' sortedN=%u",
                (int)pass.index, pass.name.c_str(), sortedN);

            for (uint32_t si = 0; si < sortedN; ++si) {
                const DrawItem& item = drawList.sortedItem(si);

                if (item.material.passIndex != pass.index) continue;

                uint8_t q = item.material.renderQueue;
                if (q < pass.minQueue || q > pass.maxQueue) continue;

                passDrawCount++;

                const Material& mat = item.material;

                // --- State ---
                if (pass.stateOverride) {
                    gpu->applyState(*pass.stateOverride);
                } else {
                    gpu->applyState(mat.state);
                }

                // --- Shader bind ---
                bool shaderChanged = (mat.shader != lastShader);
                if (shaderChanged) {
                    gpu->bindShader(mat.shader);
                    lastShader   = mat.shader;
                    lastMaterial = nullptr;
                    lastMaterialData = nullptr;

                    uploadPerPassUniforms(mat.shader, ctx.viewProj, ctx.cameraPos);
                    uploadMaterialUniforms(mat);
                }

                // --- Texture bind ---
                if (!lastMaterial || !mat.sameBinding(*lastMaterial)) {
                    for (int i = 0; i < 8; ++i) {
                        TexHandle t = mat.textures[i];
                        if (!t.Valid()) t = gpu->getWhiteTexture();
                        gpu->bindTexture(static_cast<uint8_t>(i), t);
                    }
                    lastMaterial = &mat;
                }

                // Re-bind shadow map after material textures (unit 5 may be overwritten)
                if (activeShadowRT.Valid()) {
                    const auto& sm = ensureShaderMeta(mat.shader);
                    if (sm.has(UniformSemantic::ShadowMap)) {
                        gpu->bindTexture(5, activeShadowRT);
                        gpu->setUniform(sm.get(UniformSemantic::ShadowMap), 5);
                    }
                }

                // --- Material-level uniforms ---
                if (!lastMaterialData || mat.data != *lastMaterialData) {
                    uploadMaterialUBO(mat);
                    lastMaterialData = &mat.data;
                }

                // --- Per-instance uniforms (transform + skinning only) ---
                uploadPerInstanceUniforms(item);

                if (item.skinMatrices && item.skinMatrixCount > 0) {
                    uploadSkinningUBO(item.skinMatrices, item.skinMatrixCount);
                }

                // --- Draw ---
                ShaderHandle sh = mat.shader;
                if (item.subMeshIndex != UINT32_MAX) {
                    gpu->drawSubMesh(item.mesh, item.subMeshIndex);
                } else if (item.instanceCount > 1 || sh == instancedMeshShader || sh == instancedMeshNormalShader || sh == instancedShadowDepthShader) {
                    uint32_t instanceVBO = instanceMgr ? instanceMgr->getGlobalInstanceVBO() : 0;
                    gpu->drawInstanced(item.mesh, item.instanceCount,
                                       item.indexOffset, item.indexCount,
                                       instanceVBO, item.instanceOffset,
                                       instanceMgr->instanceLayout());
                } else {
                    gpu->draw(item.mesh, item.indexOffset, item.indexCount);
                }
            }

            Log(LogLvl::Debug, "[flushOnePass] pass[%d] '%s' drew %u items (sortedN=%u)",
                (int)pass.index, pass.name.c_str(), passDrawCount, sortedN);
        } // end cascade loop

        // Reset scissor after CSM passes
        if (pass.isCSMShadowPass && csmEnabled) {
            gpu->setScissor(0, 0, 0, 0);
        }

        // Draw particles at the end of the main 3D geometry pass (after geometry
        // items, before onPassEnd). FrameData UBO is already bound and uploaded.
        if (particles && pass.type == RenderPass::Type::Geometry && !pass.isCSMShadowPass) {
            Mat4 view = glm::mat4(1.0f);
            if (pass.camera3D) {
                view = ViewMat(*pass.camera3D);
            } else if (useCamera3D) {
                view = ViewMat(mainCamera3D);
            }
            particles->render(view);
        }

        // --- User callback: onPassEnd ---
        if (pass.onPassEnd) pass.onPassEnd(gpu, pass);
    }

    // -----------------------------------------------------------------
    //  Pass context setup (shared by flushOnePass / flushOnePassBatched)
    // -----------------------------------------------------------------

    struct PassContext {
        Mat4 viewProj;
        Vec3 cameraPos;
        float aspect;
    };

    // Resolve the actual render target for this pass.
    // When PostFX is active, Geometry passes targeting the screen are redirected
    // to sceneRT via overrideTarget, so PostFX can process the scene later.
    // Without override, the pass uses its original target from the Pipeline.
    PassContext setupPassContext(const RenderPass& pass, float aspect, RTHandle overrideTarget = {}) {
        RTHandle resolvedTarget = overrideTarget.Valid() ? overrideTarget : pass.target;
        bool resolvedIsScreen = !resolvedTarget.Valid();

        Log(LogLvl::Debug, "[setupPass] pass[%d] '%s' target.Valid=%d cam3d=%p cam2d=%p isScreenTarget=%d",
            (int)pass.index, pass.name.c_str(),
            (int)resolvedTarget.Valid(), (void*)pass.camera3D, (void*)pass.camera2D,
            (int)resolvedIsScreen);
        gpu->bindRT(resolvedTarget);

        if (pass.hasViewportOverride()) {
            gpu->setViewport(pass.vpX, pass.vpY, pass.vpWidth, pass.vpHeight);
            aspect = static_cast<float>(pass.vpWidth) / static_cast<float>(pass.vpHeight);
        } else if (resolvedTarget.Valid()) {
            auto sz = gpu->getRTSize(resolvedTarget);
            int rtW = (sz.first > 0) ? sz.first : frameW;
            int rtH = (sz.second > 0) ? sz.second : frameH;
            gpu->setViewport(0, 0, rtW, rtH);
            aspect = static_cast<float>(rtW) / static_cast<float>(rtH);
        } else {
            gpu->setViewport(0, 0, frameW, frameH);
        }

        if (pass.hasScissor()) {
            gpu->setScissor(pass.scissorX, pass.scissorY, pass.scissorW, pass.scissorH);
        } else {
            gpu->setScissor(0, 0, 0, 0);
        }

        // Compute viewProj/cameraPos (needed by both skybox and the returned PassContext).
        Mat4 vp;
        Vec3 camPos = Vec3(0.0f);
        if (pass.camera3D) {
            vp     = ViewProjMat(*pass.camera3D, aspect);
            camPos = pass.camera3D->position;
        } else if (pass.camera2D) {
            Mat4 proj = glm::ortho(0.0f, static_cast<float>(frameW),
                                   static_cast<float>(frameH), 0.0f,
                                   -1.0f, 1.0f);
            Mat4 view = CamMat2D(*pass.camera2D);
            vp = proj * view;
        } else if (resolvedIsScreen || pass.type == RenderPass::Type::Geometry) {
            if (useCamera3D) {
                vp     = ViewProjMat(mainCamera3D, aspect);
                camPos = mainCamera3D.position;
            } else {
                Mat4 proj = glm::ortho(0.0f, static_cast<float>(frameW),
                                       static_cast<float>(frameH), 0.0f,
                                       -1.0f, 1.0f);
                Mat4 view = CamMat2D(mainCamera2D);
                vp = proj * view;
            }
        } else {
            vp = Mat4(1.0f);
        }

        if (pass.clearFlags) {
            gpu->clear(pass.clearFlags, pass.clearColor, pass.clearDepth);
        }

        if (pass.onPassBegin) pass.onPassBegin(gpu, pass);

        return {vp, camPos, aspect};
    }

    // -----------------------------------------------------------------
    //  UBO upload methods (Uber Shader v2 system)
    //
    //  These write to CPU-side structs then push to GPU via glBufferSubData.
    //  Called in place of the old per-uniform setUniform* calls.
    // -----------------------------------------------------------------

    void bindAllUBOs() {
        gpu->bindUBO(uboFrame,    static_cast<uint8_t>(UBOSlot::FrameData));
        gpu->bindUBO(uboMaterial, static_cast<uint8_t>(UBOSlot::MaterialData));
        gpu->bindUBO(uboSkinning, static_cast<uint8_t>(UBOSlot::SkinningData));
    }

    void uploadFrameUBO(const Mat4& viewProj, const Vec3& cameraPos) {
        cpuFrameData.viewProj = viewProj;
        cpuFrameData.cameraPos = cameraPos;
        cpuFrameData.lightDir   = activeLightDir;
        cpuFrameData.lightColor = activeLightColor;
        cpuFrameData.ambient    = activeAmbient;
        cpuFrameData.shadowBias      = activeShadowBias;
        cpuFrameData.shadowNormalBias = activeShadowNormalBias;
        cpuFrameData.time = static_cast<float>(
            std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count());

        // Zero the padding (between original fields and CSM extension)
        std::memset(&cpuFrameData.cascadeCount, 0, sizeof(float) * 5);

        if (csmEnabled) {
            int n = csm.cascadeCount();

            // Backward compat: lightVP = cascade 0 VP
            cpuFrameData.lightVP = csm.cascade(0).lightVP;

            // Per-cascade data
            for (int i = 0; i < 3; ++i) {
                if (i < n - 1) {
                    cpuFrameData.cascadeVP[i] = csm.cascade(i + 1).lightVP;
                } else {
                    cpuFrameData.cascadeVP[i] = Mat4(1.0f);
                }
            }

            cpuFrameData.cascadeSplits = csm.cascadeSplitsVec4();
            cpuFrameData.cascadeCount = static_cast<float>(n);
        } else {
            cpuFrameData.lightVP       = activeLightVP;
            cpuFrameData.cascadeCount  = activeShadowRT.Valid() ? 1.0f : 0.0f;
            cpuFrameData.cascadeSplits = Vec4(0.0f);
            for (int i = 0; i < 3; ++i)
                cpuFrameData.cascadeVP[i] = Mat4(1.0f);
        }

        gpu->updateUBO(uboFrame, 0, &cpuFrameData, sizeof(FrameData));
    }

    void uploadMaterialUBO(const Material& mat) {
        gpu->updateUBO(uboMaterial, 0, &mat.data, sizeof(MaterialData));
    }

    void uploadSkinningUBO(const Mat4* bones, uint32_t count) {
        if (!bones || count == 0 || !uboSkinning.Valid()) return;
        uint32_t n = std::min(count, kMaxSkinBones);
        SkinningData skin{};
        memcpy(skin.skinMatrix, bones, n * sizeof(Mat4));
        gpu->updateUBO(uboSkinning, 0, &skin, sizeof(SkinningData));
    }

    // -----------------------------------------------------------------
    //  Per-pass uniform upload (called once per shader bind)
    //
    //  Uploads viewProj and cameraPos to shader-specific indices.
    //  These DO NOT live in Material's UniformBlock.
    // -----------------------------------------------------------------

    void uploadPerPassUniforms(ShaderHandle sh, const Mat4& viewProj, const Vec3& cameraPos) {
        const ShaderMeta& meta = ensureShaderMeta(sh);

        if (meta.has(UniformSemantic::ViewProj))
            gpu->setUniform(meta.get(UniformSemantic::ViewProj), viewProj);
        if (meta.has(UniformSemantic::CameraPos))
            gpu->setUniform(meta.get(UniformSemantic::CameraPos), cameraPos);

        if (activeShadowRT.Valid()) {
            if (meta.has(UniformSemantic::LightVP))
                gpu->setUniform(meta.get(UniformSemantic::LightVP), activeLightVP);
            if (meta.has(UniformSemantic::ShadowMap)) {
                gpu->bindTexture(5, activeShadowRT);
                gpu->setUniform(meta.get(UniformSemantic::ShadowMap), 5);
            }
            if (meta.has(UniformSemantic::ShadowBias))
                gpu->setUniform(meta.get(UniformSemantic::ShadowBias), activeShadowBias);
            if (meta.has(UniformSemantic::ShadowNormalBias))
                gpu->setUniform(meta.get(UniformSemantic::ShadowNormalBias), activeShadowNormalBias);
        }

        // When PostFX is active and will handle gamma encoding, output linear color.
        if (meta.has(UniformSemantic::LinearOutput)) {
            float linearOut = postfxStack.needsSceneRT() ? 1.0f : 0.0f;
            gpu->setUniform(meta.get(UniformSemantic::LinearOutput), linearOut);
        }
    }

    // -----------------------------------------------------------------
    //  Material-level uniform upload (called only when material changes)
    // -----------------------------------------------------------------

    void uploadMaterialUniforms(const Material& mat) {
        const ShaderMeta& meta = ensureShaderMeta(mat.shader);

        bool hasMaterialSemantics =
            meta.has(UniformSemantic::AlbedoMap) ||
            meta.has(UniformSemantic::NormalMap) ||
            meta.has(UniformSemantic::BoneTex);

        if (!hasMaterialSemantics) return;

        if (meta.has(UniformSemantic::AlbedoMap)) {
            gpu->setUniform(meta.get(UniformSemantic::AlbedoMap), 0);
        }
        if (meta.has(UniformSemantic::NormalMap)) {
            gpu->setUniform(meta.get(UniformSemantic::NormalMap), 2);
        }
        if (meta.has(UniformSemantic::BoneTex)) {
            gpu->setUniform(meta.get(UniformSemantic::BoneTex), 1);
        }
    }

    // -----------------------------------------------------------------
    //  Per-instance uniform upload (called for every DrawItem)
    // -----------------------------------------------------------------

    void uploadPerInstanceUniforms(const DrawItem& item) {
        const ShaderMeta& meta = ensureShaderMeta(item.material.shader);

        bool isInstanced = !meta.has(UniformSemantic::Model);

        if (!isInstanced && meta.has(UniformSemantic::Model))
            gpu->setUniform(meta.get(UniformSemantic::Model), item.transform);

        if (!isInstanced && meta.has(UniformSemantic::NormalMat))
            gpu->setUniform(meta.get(UniformSemantic::NormalMat),
                         Mat3(glm::transpose(glm::inverse(item.transform))));

        if (meta.has(UniformSemantic::SkinMatrix) && item.skinMatrices && item.skinMatrixCount > 0) {
            uint32_t safeCount = std::min(item.skinMatrixCount, kMaxSkinBones);
            gpu->setUniformMat4Array(meta.get(UniformSemantic::SkinMatrix),
                                     item.skinMatrices, safeCount);
        }
    }

    // -----------------------------------------------------------------
    //  Default 2D camera
    // -----------------------------------------------------------------

    Camera2D makeDefaultCamera2D() const {
        Camera2D cam;
        cam.target   = Vec2(static_cast<float>(frameW) * 0.5f,
                            static_cast<float>(frameH) * 0.5f);
        cam.offset   = cam.target;
        cam.zoom     = 1.0f;
        cam.rotation = 0.0f;
        return cam;
    }

    // -----------------------------------------------------------------
    //  PostFX scene RT management (Phase 1)
    //
    //  These methods handle redirecting geometry rendering to an
    //  off-screen RT when PostFX is active, then blitting the result.
    // -----------------------------------------------------------------

    void ensureSceneRT(int w, int h, Fmt fmt) {
        if (sceneRT.Valid() && sceneRTW == w && sceneRTH == h && sceneRTFmt == fmt) {
            return;
        }
        if (sceneRT.Valid()) {
            gpu->destroyRT(sceneRT);
            sceneRT = kNullRT;
        }

        RTDesc desc;
        desc.width    = w;
        desc.height   = h;
        desc.colorFmt = fmt;
        desc.depthFmt = Fmt::D24S8;
        desc.hasColor = true;
        desc.hasDepth = true;

        sceneRT = gpu->createRT(desc);
        sceneRTW = w;
        sceneRTH = h;
        sceneRTFmt = fmt;

        if (sceneRT.Valid()) {
            Log(LogLvl::Info, "[Renderer] Scene RT created: %dx%d (%s)", w, h,
                fmt == Fmt::RGBA16F ? "RGBA16F" : "RGBA8");
        } else {
            Log(LogLvl::Error, "[Renderer] Failed to create scene RT: %dx%d", w, h);
        }
    }

    // -----------------------------------------------------------------
    //  Cache shader metadata from UniformSemantic tags
    // -----------------------------------------------------------------
    //  Lazy shader metadata: auto-cache on first encounter
    //
    //  Built-in shaders are cached at init() via cacheShaderMeta().
    //  User-created shaders (via CreateShader()) are cached here on
    //  first use, by querying the GPU for standard semantic names.
    // -----------------------------------------------------------------

    const ShaderMeta& ensureShaderMeta(ShaderHandle sh) {
        auto it = shaderMeta.find(sh.value);
        if (it != shaderMeta.end()) return it->second;

        if (!sh.Valid()) {
            static ShaderMeta s_empty;
            return s_empty;
        }

        gpu->bindShader(sh);
        ShaderMeta meta;
        meta.fill();

        static const struct { UniformSemantic sem; const char* name; } kKnown[] = {
            { UniformSemantic::ViewProj,       "u_viewProj" },
            { UniformSemantic::CameraPos,      "u_cameraPos" },
            { UniformSemantic::Model,          "u_model" },
            { UniformSemantic::NormalMat,      "u_normalMat" },
            { UniformSemantic::AlbedoMap,      "u_albedo" },
            { UniformSemantic::NormalMap,      "u_normalMap" },
            { UniformSemantic::BoneTex,        "u_boneTex" },
            { UniformSemantic::Texture,        "u_texture" },
            { UniformSemantic::Intensity,      "u_intensity" },
            { UniformSemantic::LightVP,        "u_lightVP" },
            { UniformSemantic::SkinMatrix,     "u_skinMatrix" },
            // Shadow mapping — these are top-level uniforms even in Uber Shaders
            // (sampler2D cannot go into UBO on WebGL2)
            { UniformSemantic::ShadowMap,      "u_shadowMap" },
            { UniformSemantic::ShadowBias,     "u_shadowBias" },
            { UniformSemantic::ShadowNormalBias,"u_shadowNormalBias" },
            // PostFX: 1.0 = output linear (PostFX handles gamma), 0.0 = encode here
            { UniformSemantic::LinearOutput,   "u_linearOutput" },
        };

        for (auto& kn : kKnown) {
            uint16_t loc = gpu->findUniform(kn.name);
            if (loc != UINT16_MAX) {
                meta.loc[(size_t)kn.sem] = loc;
            }
        }

        shaderMeta[sh.value] = std::move(meta);
        return shaderMeta[sh.value];
    }
};

// =========================================================================
//  Renderer public methods
// =========================================================================

Renderer::Renderer() : impl(std::make_unique<Impl>()) {}
Renderer::~Renderer() { if (impl && impl->initialized) shutdown(); }

bool Renderer::init(GPUDevice* gpu, const RendererConfig& config) {
    return impl->init(gpu, config);
}

void Renderer::shutdown() {
    impl->shutdown();
}

void Renderer::beginFrame(int width, int height) {
    impl->frameW = width;
    impl->frameH = height;
    impl->gpu->resetStats();
    impl->drawList.clear();
    impl->beginBatch();

    // Clear global instance buffer for new frame
    if (impl->instanceMgr) {
        impl->instanceMgr->beginFrame();
    }
}

void Renderer::endFrame() {
    impl->flushBatchToDrawList();

    if (impl->instanceMgr) {
        impl->instanceMgr->flushToGPU();
    }

    if (impl->csmEnabled && impl->useCamera3D) {
        impl->csm.update(impl->mainCamera3D, impl->activeLightDir, impl->frameW, impl->frameH);
    }

    bool postfxActive = impl->postfxStack.isActive() && impl->postfxStack.needsSceneRT();

    if (postfxActive && !impl->hasPostFXPass) {
        Log(LogLvl::Warn, "[Renderer] PostFX active but Pipeline has no PostFX pass — skipping redirect");
    }

    // Ensure sceneRT exists at the right resolution when PostFX is active.
    // sceneRT is the intermediate target where 3D geometry renders into,
    // so PostFX can read it as input before writing to the screen.
    if (postfxActive && impl->hasPostFXPass) {
        impl->ensureSceneRT(impl->frameW, impl->frameH, impl->postfxStack.sceneRTFormat());
    }

    float windowAspect = (impl->frameH > 0)
        ? static_cast<float>(impl->frameW) / static_cast<float>(impl->frameH) : 1.0f;

    // Lambda: flush a single draw pass with optional target override.
    // overrideTarget replaces pass.target without mutating the Pipeline.
    // Used to redirect Geometry passes to sceneRT when PostFX is active.
    auto flushDrawPass = [&](RenderPass& pass, RTHandle overrideTarget = {}) {
        RTHandle resolvedTarget = overrideTarget.Valid() ? overrideTarget : pass.target;
        float aspect = windowAspect;
        if (resolvedTarget.Valid()) {
            auto [rtW, rtH] = impl->gpu->getRTSize(resolvedTarget);
            if (rtW > 0 && rtH > 0)
                aspect = static_cast<float>(rtW) / static_cast<float>(rtH);
        }

        impl->computeSortKeysForPass(pass, aspect);
        impl->drawList.sort();

        if (impl->config.enableAutoBatching && impl->batchBuilder) {
            auto result = impl->batchBuilder->build(impl->drawList, impl->drawList.sortedData(), impl->drawList.sortedCount());
            impl->flushOnePassBatched(pass, aspect, result, overrideTarget);
        } else {
            impl->flushOnePass(pass, aspect, overrideTarget);
        }
    };

    // Main flush loop: iterate Pipeline passes in order, dispatch by Type.
    // Geometry passes may be redirected to sceneRT when PostFX is active.
    // PostFX passes execute the effect chain (sceneRT → screen).
    // Overlay passes always render directly to screen (after PostFX).
    for (auto& pass : impl->pipeline) {
        switch (pass.type) {
        case RenderPass::Type::Geometry: {
            // When PostFX is active and this pass targets the screen,
            // redirect to sceneRT so PostFX can process the scene later.
            RTHandle redirect = (postfxActive && impl->hasPostFXPass && pass.isScreenTarget())
                                ? impl->sceneRT : RTHandle{};
            flushDrawPass(pass, redirect);
            break;
        }

        case RenderPass::Type::PostFX:
            // Execute PostFX chain: reads sceneRT, writes to screen.
            if (postfxActive) {
                impl->postfxStack.execute(impl->sceneRT, impl->frameW, impl->frameH);
            }
            break;

        case RenderPass::Type::Overlay:
            // 2D overlay always renders directly to screen (after PostFX).
            flushDrawPass(pass);
            break;

        default:
            Log(LogLvl::Warn, "[Renderer] Unknown pass type %d in pass[%d] '%s'",
                (int)pass.type, (int)pass.index, pass.name.c_str());
            break;
        }
    }

    impl->lastStats = impl->gpu->stats();
}

void Renderer::setPipeline(const Pipeline& pipeline) {
    impl->pipeline = pipeline;

    impl->hasPostFXPass = false;
    for (const auto& p : impl->pipeline) {
        if (p.type == RenderPass::Type::PostFX) { impl->hasPostFXPass = true; break; }
    }
}

Pipeline& Renderer::pipeline() { return impl->pipeline; }
const Pipeline& Renderer::pipeline() const { return impl->pipeline; }

void Renderer::setCamera(const Camera3D& cam) {
    impl->mainCamera3D = cam;
    impl->useCamera3D  = true;
}

void Renderer::setCamera(const Camera2D& cam) {
    impl->mainCamera2D = cam;
    impl->useCamera3D  = false;
}

Camera3D& Renderer::camera3D() { return impl->mainCamera3D; }
Camera2D& Renderer::camera2D() { return impl->mainCamera2D; }

void Renderer::set2DPassIndex(uint8_t passIndex) {
    impl->default2DPassIndex = passIndex;
}

uint8_t Renderer::get2DPassIndex() const {
    return impl->default2DPassIndex;
}

void Renderer::setShadowMap(RTHandle shadowRT, const Mat4& lightVP, const Vec3& lightDir) {
    impl->activeShadowRT  = shadowRT.Valid() ? impl->gpu->getRTColorTexture(shadowRT) : TexHandle{};
    impl->activeLightVP   = lightVP;
    impl->activeLightDir  = glm::normalize(lightDir);
}

void Renderer::setLight(const Vec3& color, const Vec3& ambient) {
    impl->activeLightColor = color;
    impl->activeAmbient    = ambient;
}

void Renderer::setShadowBias(float constantBias, float normalBias) {
    impl->activeShadowBias       = constantBias;
    impl->activeShadowNormalBias = normalBias;
}

// =========================================================================
//  CSM (Cascaded Shadow Maps) implementation
// =========================================================================

void Renderer::enableCSM(const CSMConfig& config) {
    impl->csm.init(config);
    impl->csmEnabled = true;

    // Create or resize atlas RT
    int atlasSize = impl->csm.atlasWidth();

    if (impl->csmAtlasCreated) {
        auto [w, h] = impl->gpu->getRTSize(impl->csmAtlasRT);
        if (w != atlasSize || h != atlasSize) {
            impl->gpu->destroyRT(impl->csmAtlasRT);
            impl->csmAtlasCreated = false;
        }
    }

    if (!impl->csmAtlasCreated) {
        RTDesc desc;
        desc.width    = atlasSize;
        desc.height   = atlasSize;
        desc.hasColor = false;
        desc.hasDepth = true;
        impl->csmAtlasRT = impl->gpu->createRT(desc);
        impl->csmAtlasCreated = true;

        Log(LogLvl::Info, "[CSM] Atlas %dx%d, %d cascades, maxDist=%.0f",
            atlasSize, atlasSize, config.cascadeCount, config.maxShadowDistance);
    }

    // [修复] 自动将Atlas depth texture绑定为当前活跃阴影贴图
    // GPUDevice对depth-only RT会自动将depth tex注册到colorTexHandle字段
    impl->activeShadowRT = impl->gpu->getRTColorTexture(impl->csmAtlasRT);

    // [调试] 验证阴影纹理是否正确获取
    if (!impl->activeShadowRT.Valid()) {
        Log(LogLvl::Error, "[CSM] Failed to get depth texture from atlas RT!");
    } else {
        Log(LogLvl::Info, "[CSM] Depth texture bound successfully");
    }
}

void Renderer::disableCSM() {
    impl->csmEnabled = false;
}

bool Renderer::isCSMEnabled() const {
    return impl->csmEnabled;
}

RTHandle Renderer::getCSMAtlasRT() const {
    return impl->csmAtlasRT;
}

const CascadeShadowMap* Renderer::getCSM() const {
    return impl->csmEnabled ? &impl->csm : nullptr;
}

void Renderer::setCSMLightDir(const Vec3& lightDir) {
    impl->activeLightDir = glm::normalize(lightDir);
}

void Renderer::setCSMLightColors(const Vec3& color, const Vec3& ambient) {
    impl->activeLightColor = color;
    impl->activeAmbient = ambient;
}

void Renderer::submit(const DrawItem& item) {
    impl->drawList.add(item);
}

void Renderer::submit(const DrawItem* items, uint32_t count) {
    impl->drawList.addBatch(items, count);
}

DrawList& Renderer::drawList() { return impl->drawList; }

// =========================================================================
//  High-level 3D draw helpers
// =========================================================================

void Renderer::drawMesh(MeshHandle mesh, const Material& mat, const Mat4& transform) {
    impl->drawList.add(DrawItem(mesh, mat, transform));
}

void Renderer::drawSubMesh(MeshHandle mesh, uint32_t subMeshIndex,
                            const Material& mat, const Mat4& transform) {
    impl->drawList.add(DrawItem(mesh, subMeshIndex, mat, transform));
}

void Renderer::drawSkinned(MeshHandle mesh, const Material& mat, const Mat4& transform,
                            const AnimationInstance& anim) {
    DrawItem item(mesh, mat, transform);
    item.skinMatrices    = anim.skinningMatricesData();
    item.skinMatrixCount = anim.skinningMatrixCount();
    impl->drawList.add(std::move(item));
}

void Renderer::drawSkinned(MeshHandle mesh, const Material& mat, const Mat4& transform,
                            const AnimationBlender& blender) {
    DrawItem item(mesh, mat, transform);
    item.skinMatrices    = blender.skinningMatricesData();
    item.skinMatrixCount = blender.skinningMatrixCount();
    impl->drawList.add(std::move(item));
}

void Renderer::drawSkinned(MeshHandle mesh, const Material& mat, const Mat4& transform,
                            const Mat4* boneMatrices, uint32_t boneCount) {
    DrawItem item(mesh, mat, transform);
    item.skinMatrices    = boneMatrices;
    item.skinMatrixCount = boneCount;
    impl->drawList.add(std::move(item));
}

// =========================================================================
//  High-level 2D draw helpers
// =========================================================================

void Renderer::drawSprite(TexHandle tex, const Rect& dst,
                           const Rect& src, Color tint, float rotation,
                           ShaderHandle shader) {
    Vec4 color = ToVec4(tint);

    Vec2 uv0(src.x,         src.y);
    Vec2 uv1(src.x + src.w, src.y);
    Vec2 uv2(src.x + src.w, src.y + src.h);
    Vec2 uv3(src.x,         src.y + src.h);

    if (std::fabs(rotation) < 0.0001f) {
        Vec2 p0(dst.x,         dst.y);
        Vec2 p1(dst.x + dst.w, dst.y);
        Vec2 p2(dst.x + dst.w, dst.y + dst.h);
        Vec2 p3(dst.x,         dst.y + dst.h);

        impl->pushQuad(p0, p1, p2, p3, uv0, uv1, uv2, uv3,
                          color, tex, BlendMode::Alpha,
                          RenderQueue::Transparent, impl->default2DPassIndex,
                          shader);
    } else {
        float cx = dst.x + dst.w * 0.5f;
        float cy = dst.y + dst.h * 0.5f;
        float hw = dst.w * 0.5f;
        float hh = dst.h * 0.5f;
        float cosR = std::cos(rotation);
        float sinR = std::sin(rotation);

        auto rot = [cx, cy, cosR, sinR](float lx, float ly) -> Vec2 {
            return Vec2(cx + lx * cosR - ly * sinR,
                        cy + lx * sinR + ly * cosR);
        };

        impl->pushQuad(rot(-hw,-hh), rot(hw,-hh), rot(hw,hh), rot(-hw,hh),
                          uv0, uv1, uv2, uv3,
                          color, tex, BlendMode::Alpha,
                          RenderQueue::Transparent, impl->default2DPassIndex,
                          shader);
    }
}

void Renderer::drawRect(const Rect& rect, Color color) {
    Vec4 c = ToVec4(color);
    Vec2 p0(rect.x,          rect.y);
    Vec2 p1(rect.x + rect.w, rect.y);
    Vec2 p2(rect.x + rect.w, rect.y + rect.h);
    Vec2 p3(rect.x,          rect.y + rect.h);
    Vec2 uv(0.5f, 0.5f);

    TexHandle white = impl->gpu->getWhiteTexture();
    BlendMode blend = (color.a < 255) ? BlendMode::Alpha : BlendMode::Disabled;

    impl->pushQuad(p0, p1, p2, p3, uv, uv, uv, uv,
                      c, white, blend, RenderQueue::Overlay, impl->default2DPassIndex);
}

void Renderer::drawCircle(Vec2 center, float radius, Color color, int segments) {
    Vec4 c = ToVec4(color);
    TexHandle white = impl->gpu->getWhiteTexture();
    BlendMode blend = (color.a < 255) ? BlendMode::Alpha : BlendMode::Disabled;

    impl->pushTriFan(center, radius, c, segments,
                        white, blend, RenderQueue::Overlay, impl->default2DPassIndex);
}

void Renderer::drawLine(Vec2 from, Vec2 to, float width, Color color) {
    Vec4 c = ToVec4(color);

    Vec2 dir = to - from;
    float len = glm::length(dir);
    if (len < 0.0001f) return;

    Vec2 norm = Vec2(-dir.y, dir.x) / len * (width * 0.5f);
    Vec2 uv(0.5f, 0.5f);

    TexHandle white = impl->gpu->getWhiteTexture();
    BlendMode blend = (color.a < 255) ? BlendMode::Alpha : BlendMode::Disabled;

    impl->pushQuad(from + norm, from - norm, to - norm, to + norm,
                      uv, uv, uv, uv,
                      c, white, blend, RenderQueue::Overlay, impl->default2DPassIndex);
}

void Renderer::drawTriangle(Vec2 a, Vec2 b, Vec2 c, Color color) {
    Vec4 col = ToVec4(color);
    Vec2 uv(0.5f, 0.5f);
    TexHandle white = impl->gpu->getWhiteTexture();
    BlendMode blend = (color.a < 255) ? BlendMode::Alpha : BlendMode::Disabled;

    uint32_t baseVert = impl->batchVertexCount;
    // [fix] Auto-flush when batch is full
    if (baseVert + 3 > impl->config.maxBatchQuads * 4) {
        impl->flushBatchToDrawList();
        impl->beginBatch();
        baseVert = 0;
    }

    impl->batchVertices.push_back({Vec3(a, 0.0f), uv, col});
    impl->batchVertices.push_back({Vec3(b, 0.0f), uv, col});
    impl->batchVertices.push_back({Vec3(c, 0.0f), uv, col});

    uint16_t base = static_cast<uint16_t>(baseVert);
    impl->batchIndices.push_back(base + 0);
    impl->batchIndices.push_back(base + 1);
    impl->batchIndices.push_back(base + 2);

    BatchCmd cmd;
    cmd.texture     = white;
    cmd.indexOffset  = impl->batchIndexCount;
    cmd.indexCount   = 3;
    cmd.blend        = blend;
    cmd.renderQueue  = RenderQueue::Overlay;
    cmd.passIndex    = impl->default2DPassIndex;
    impl->batchCmds.push_back(cmd);

    impl->batchVertexCount += 3;
    impl->batchIndexCount  += 3;
}

void Renderer::drawDepthDebug(TexHandle depthTex, const Rect& dst) {
    if (!depthTex.Valid() || !impl->depthVisualizeShader.Valid()) return;

    Vec2 p0(dst.x,         dst.y);
    Vec2 p1(dst.x + dst.w, dst.y);
    Vec2 p2(dst.x + dst.w, dst.y + dst.h);
    Vec2 p3(dst.x,         dst.y + dst.h);

    impl->pushQuad(p0, p1, p2, p3,
                      {0,0}, {1,0}, {1,1}, {0,1},
                      {1,1,1,1}, depthTex, BlendMode::Disabled,
                      RenderQueue::Overlay, impl->default2DPassIndex,
                      impl->depthVisualizeShader);
}

// =========================================================================
//  State queries
// =========================================================================

const FrameStats& Renderer::lastFrameStats() const { return impl->lastStats; }
int Renderer::frameWidth() const  { return impl->frameW; }
int Renderer::frameHeight() const { return impl->frameH; }
GPUDevice* Renderer::gpu() const  { return impl->gpu; }
bool Renderer::isReady() const    { return impl->initialized; }

// =========================================================================
//  Post-Processing (PostFX)
// =========================================================================

PostFXStack& Renderer::postfxStack()             { return impl->postfxStack; }
const PostFXStack& Renderer::postfxStack() const { return impl->postfxStack; }

void Renderer::setPostFXActive(bool active) {
    impl->postfxStack.setActive(active);
}

bool Renderer::isPostFXActive() const {
    return impl->postfxStack.isActive();
}

void Renderer::setSkybox(Skybox* sky) {
    impl->skybox = sky;
}

void Renderer::setParticleManager(ParticleManager* pm) {
    impl->particles = pm;
}

// =========================================================================
//  Instanced skinned rendering implementation
// =========================================================================

void Renderer::submitSkinnedInstances(MeshHandle mesh, const Material& mat,
                                      const Mat4* transforms,
                                      const AnimationInstance* const* anims,
                                      uint32_t count) {
    if (!impl->gpu || count == 0 || !transforms || !anims) return;
    if (!impl->instanceMgr) return;

    // Use InstanceManager to pack bone matrices and instance data
    auto packResult = impl->instanceMgr->packSkinned(transforms, anims, count);
    if (packResult.instanceCount == 0) return;

    // Upload bone texture to GPU
    impl->instanceMgr->uploadBoneTexture(packResult.bonePixels,
                                     packResult.boneTexWidth,
                                     packResult.boneTexHeight);

    // Build material copy with bone texture in slot 1
    Material instanceMat = mat;
    instanceMat.textures[1] = impl->instanceMgr->boneTexture();

    // Submit single DrawItem covering all instances
    DrawItem item(mesh, instanceMat, Mat4(1.0f));
    item.instanceCount   = packResult.instanceCount;
    item.instanceOffset  = packResult.instanceOffset;
    item.skinMatrices    = nullptr;
    item.skinMatrixCount = 0;
    impl->drawList.add(std::move(item));
}

void Renderer::submitSkinnedInstancesShadow(MeshHandle mesh,
                                            const Mat4* transforms,
                                            const AnimationInstance* const* anims,
                                            uint32_t count) {
    if (!impl->gpu || count == 0 || !transforms || !anims) return;
    if (!impl->instanceMgr) return;

    auto packResult = impl->instanceMgr->packSkinned(transforms, anims, count);
    if (packResult.instanceCount == 0) return;

    impl->instanceMgr->uploadBoneTexture(packResult.bonePixels,
                                     packResult.boneTexWidth,
                                     packResult.boneTexHeight);

    Material shadowMat;
    shadowMat.shader      = impl->instancedShadowDepthShader;
    shadowMat.textures[1] = impl->instanceMgr->boneTexture();

    DrawItem item(mesh, shadowMat, Mat4(1.0f));
    item.instanceCount   = packResult.instanceCount;
    item.instanceOffset  = packResult.instanceOffset;
    item.skinMatrices    = nullptr;
    item.skinMatrixCount = 0;
    impl->drawList.add(std::move(item));
}

void Renderer::submitStaticInstances(MeshHandle mesh, const Material& mat,
                                     const Mat4* transforms, uint32_t count) {
    if (!impl->gpu || count == 0 || !transforms) return;
    if (!impl->instanceMgr) return;

    uint32_t n = std::min(count, InstanceManager::kMaxInstances);

    // Build InstanceData3D array (transform only, no bone data)
    std::vector<InstanceData3D> data(n);
    for (uint32_t i = 0; i < n; ++i) {
        data[i].setTransform(transforms[i]);
        data[i].setColor(Vec4(1.0f, 1.0f, 1.0f, 1.0f));
    }

    // Append to global instance buffer and get offset
    uint32_t offset = impl->instanceMgr->appendInstanceData(data.data(), n);

    DrawItem item(mesh, mat, Mat4(1.0f));
    item.instanceCount   = n;
    item.instanceOffset  = offset;
    item.skinMatrices    = nullptr;
    item.skinMatrixCount = 0;
    impl->drawList.add(std::move(item));
}

void Renderer::submitStaticInstancesShadow(MeshHandle mesh, const Material* userShadowMat,
                                           const Mat4* transforms, uint32_t count) {
    if (!impl->gpu || count == 0 || !transforms) return;
    if (!impl->instanceMgr) return;

    uint32_t n = std::min(count, InstanceManager::kMaxInstances);

    // Build InstanceData3D array (transform only, same as submitStaticInstances)
    std::vector<InstanceData3D> data(n);
    for (uint32_t i = 0; i < n; ++i) {
        data[i].setTransform(transforms[i]);
        data[i].setColor(Vec4(1.0f, 1.0f, 1.0f, 1.0f));
    }

    // Append to global instance buffer and get offset
    uint32_t offset = impl->instanceMgr->appendInstanceData(data.data(), n);

    // Build shadow material
    Material shadowMat;
    if (userShadowMat) {
        shadowMat = *userShadowMat;
    } else {
        shadowMat.shader = impl->staticInstancedShadowDepthShader;
    }
    shadowMat.state.cull = CullFace::Back;

    // Store alpha-test params in MaterialData so flushOnePass can upload them.
    // No GPU calls here — all binding happens during flush.
    if (userShadowMat) {
        shadowMat.data.alphaCutoff = userShadowMat->data.alphaCutoff;
        if (userShadowMat->textures[0].Valid()) {
            shadowMat.textures[0] = userShadowMat->textures[0];
        }
    }

    DrawItem item(mesh, shadowMat, Mat4(1.0f));
    item.instanceCount   = n;
    item.instanceOffset  = offset;
    item.skinMatrices    = nullptr;
    item.skinMatrixCount = 0;
    impl->drawList.add(std::move(item));
}

MaterialHandle Renderer::createMaterial(const Material& mat) {
    auto h = impl->materialHandleAlloc.allocate();
    impl->materialSlots.insertAt(h.value, mat);
    return h;
}

const Material* Renderer::getMaterial(MaterialHandle h) const {
    return impl->materialSlots.get(h.value);
}

Material* Renderer::getMaterial(MaterialHandle h) {
    return impl->materialSlots.get(h.value);
}

void Renderer::updateMaterial(MaterialHandle h, const Material& mat) {
    if (auto* m = impl->materialSlots.get(h.value))
        *m = mat;
}

void Renderer::destroyMaterial(MaterialHandle h) {
    if (!h.Valid()) return;
    auto newGen = impl->materialSlots.remove(h.value);
    if (newGen > 0)
        impl->materialHandleAlloc.recycle(h.Index(), newGen);
}

} // namespace spt3d