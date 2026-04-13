// spt3d/src/render/ShaderAssembler.cpp — Uber Shader assembly engine (v3 CSM)
//
// v3 changes:
//   - FrameData UBO extended with CSM fields (offset 224+)
//   - Shadow-receive shaders use CSM cascade evaluation instead of single-map PCF
//   - Removed v_lightSpacePos varying (CSM does per-fragment cascade lookup)
//   - Padding between original FrameData and CSM extension uses 5 explicit floats
//     to align mat4 array to 16-byte boundary (std140 requirement)
//
// DROP-IN REPLACEMENT for the original ShaderAssembler.cpp.
// Requires: updated ShaderChunks.h (v3), UBOLayouts.h (v3)

#include "ShaderAssembler.h"
#include "ShaderChunks.h"
#include "UBOLayouts.h"
#include "GPUDevice.h"

#include <sstream>

namespace spt3d {

// =========================================================================
//  Static cache storage
// =========================================================================

std::unordered_map<VariantKey, ShaderAssembler::CacheEntry, VariantKeyHash>
    ShaderAssembler::s_cache;

// =========================================================================
//  Public API (unchanged from v2)
// =========================================================================

ShaderHandle ShaderAssembler::assemble(GPUDevice* device, const VariantKey& key) {
    VariantKey pruned = key;
    if (isDepthOnly(pruned)) {
        pruned.setNormalMap(false);
        pruned.setShadowReceive(false);
    } else if (!isForwardLit(pruned)) {
        pruned.setShadowReceive(false);
    }

    auto it = s_cache.find(pruned);
    if (it != s_cache.end()) {
        return it->second.handle;
    }

    CacheEntry entry;
    entry.vertexSource   = buildVertexShader(pruned);
    entry.fragmentSource = buildFragmentShader(pruned);

    ShaderDesc desc;
    desc.name = variantName(pruned);
    desc.vertexSource   = entry.vertexSource;
    desc.fragmentSource = entry.fragmentSource;

    entry.handle = device->createShader(desc);
    if (!entry.handle.Valid()) {
        Log(LogLvl::Error, "[ShaderAssembler] FAILED to assemble '%s'", desc.name.c_str());
        return kNullShader;
    }
    s_cache[pruned] = entry;

    return entry.handle;
}

void ShaderAssembler::clearCache() { s_cache.clear(); }

uint32_t ShaderAssembler::cacheSize() { return static_cast<uint32_t>(s_cache.size()); }

// =========================================================================
//  Internal helpers
// =========================================================================

bool ShaderAssembler::needsShadowVaryings(const VariantKey& key) {
    if (isDepthOnly(key)) {
        return key.alphaTest();
    }
    // [v3 CSM] Shadow-receive no longer needs v_lightSpacePos.
    // CSM evaluates shadow per-fragment using v_worldPos + cascadeVP[].
    return false;
}

// =========================================================================
//  Uniform block generation (v3 — CSM-aware FrameData)
// =========================================================================

std::string ShaderAssembler::generateUniformBlocks(const VariantKey& key) {
    std::ostringstream src;

    // --- Block 0: FrameData ---
    // Layout matches C++ FrameData exactly (UBOLayouts.h):
    //   0:   mat4 u_viewProj
    //   64:  mat4 u_lightVP        (= cascade 0 VP)
    //   128: vec3 u_cameraPos + pad
    //   144: vec3 u_lightDir + pad
    //   160: vec3 u_lightColor + pad
    //   176: vec3 u_ambient + pad
    //   192: float u_shadowBias
    //   196: float u_shadowNormalBias
    //   200: float u_time
    //   204: float u_cascadeCount
    //   208: mat4 u_cascadeVP[3]  (cascades 1-3; offset 208 = 13*16, aligned)
    //   400: vec4 u_cascadeSplits
    src << R"(
layout(std140) uniform FrameData {
    mat4 u_viewProj;
    mat4 u_lightVP;
    vec3 u_cameraPos;   float _pad_cam;
    vec3 u_lightDir;    float _pad_dir;
    vec3 u_lightColor;  float _pad_col;
    vec3 u_ambient;     float _pad_amb;
    float u_shadowBias;
    float u_shadowNormalBias;
    float u_time;
    float u_cascadeCount;
)";

    // CSM extension: only when shadowReceive + forward pass
    if (key.shadowReceive() && !isDepthOnly(key)) {
        src << R"(
    mat4  u_cascadeVP[3];
    vec4  u_cascadeSplits;
)";
    }

    src << "};\n";

    // --- Block 1: MaterialData ---
    if (!isDepthOnly(key) || key.alphaTest()) {
        src << R"(
layout(std140) uniform MaterialData {
    vec4  u_baseColor;
    vec3  u_emissive;    float _pad_em;
    float u_alphaCutoff;
    float u_shininess;
    float u_metallic;
    float u_roughness;
};
)";
    }

    // Per-draw model matrix (non-instanced)
    if (!isInstanced(key)) {
        src << "uniform mat4 u_model;\n";
        if (!isDepthOnly(key))
            src << "uniform mat3 u_normalMat;\n";
    }

    // SkinningData UBO (CPU-skinned, non-instanced)
    if (isSkinned(key) && !isInstanced(key)) {
        src << R"(
layout(std140) uniform SkinningData {
    mat4 u_skinMatrix[192];
};
)";
    }

    // Bone texture (GPU-instanced skinning)
    if (isSkinned(key) && isInstanced(key))
        src << "uniform sampler2D u_boneTex;\n";

    return src.str();
}

// =========================================================================
//  Vertex shader attributes (unchanged from v2)
// =========================================================================

std::string ShaderAssembler::generateAttributes_VS(const VariantKey& key) {
    std::ostringstream src;
    src << "layout(location = 0) in vec3 a_position;\n";
    src << "layout(location = 1) in vec3 a_normal;\n";
    src << "layout(location = 2) in vec2 a_uv0;\n";
    if (!isDepthOnly(key))
        src << "layout(location = 3) in vec4 a_color0;\n";
    if (key.normalMap())
        src << "layout(location = 4) in vec4 a_tangent;\n";
    if (isSkinned(key)) {
        src << "layout(location = 8) in uvec4 a_joints0;\n";
        src << "layout(location = 10) in vec4 a_weights0;\n";
    }
    if (isInstanced(key)) {
        src << "layout(location = 12) in vec4 i_modelCol0;\n";
        src << "layout(location = 13) in vec4 i_modelCol1;\n";
        src << "layout(location = 14) in vec4 i_modelCol2;\n";
        if (!isDepthOnly(key))
            src << "layout(location = 15) in vec4 i_color;\n";
    }
    return src.str();
}

// =========================================================================
//  Varyings (v3 — v_lightSpacePos removed for shadow-receive)
// =========================================================================

std::string ShaderAssembler::generateVaryings_VS(const VariantKey& key) {
    std::ostringstream src;
    if (!isDepthOnly(key) || key.alphaTest())
        src << "out vec3 v_worldPos;\n";
    if (!isDepthOnly(key)) {
        src << "out vec3 v_normal;\n";
        src << "out vec2 v_uv;\n";
        src << "out vec4 v_color;\n";
    } else if (key.alphaTest()) {
        src << "out vec2 v_uv;\n";
    }
    if (needsShadowVaryings(key))
        src << "out vec4 v_lightSpacePos;\n";
    if (!isDepthOnly(key) && isInstanced(key))
        src << "out vec4 v_instanceColor;\n";
    if (key.normalMap())
        src << "out vec4 v_tangent;\n";
    return src.str();
}

std::string ShaderAssembler::generateVaryings_FS(const VariantKey& key) {
    std::ostringstream src;
    if (!isDepthOnly(key) || key.alphaTest())
        src << "in vec3 v_worldPos;\n";
    if (!isDepthOnly(key)) {
        src << "in vec3 v_normal;\n";
        src << "in vec2 v_uv;\n";
        src << "in vec4 v_color;\n";
    } else if (key.alphaTest()) {
        src << "in vec2 v_uv;\n";
    }
    if (needsShadowVaryings(key))
        src << "in vec4 v_lightSpacePos;\n";
    if (!isDepthOnly(key) && isInstanced(key))
        src << "in vec4 v_instanceColor;\n";
    if (key.normalMap())
        src << "in vec4 v_tangent;\n";
    return src.str();
}

// =========================================================================
//  Fragment shader samplers (unchanged from v2)
// =========================================================================

std::string ShaderAssembler::generateSamplers_FS(const VariantKey& key) {
    std::ostringstream src;
    src << "uniform sampler2D u_albedo;\n";
    if (key.normalMap())
        src << "uniform sampler2D u_normalMap;\n";
    if (key.shadowReceive() && !isDepthOnly(key))
        src << "uniform sampler2D u_shadowMap;\n";
    return src.str();
}

// =========================================================================
//  Vertex shader main() (v3 — shadow coords removed for CSM)
// =========================================================================

std::string ShaderAssembler::generateVS_Main(const VariantKey& key) {
    std::ostringstream src;

    bool gpuBoneTex = isSkinned(key) && isInstanced(key);
    bool cpuSkin    = isSkinned(key) && !isInstanced(key);

    if (gpuBoneTex) {
        src << ShaderChunks::kBoneTexFetch;
        src << "\n";
    }

    src << "\nvoid main() {\n";

    // Model matrix + skinning
    if (isInstanced(key)) {
        src << ShaderChunks::kPackedModel;
        src << "    mat3 modelMat3 = mat3(model);\n";
        if (gpuBoneTex) {
            src << "    ivec4 j = ivec4(a_joints0);\n";
            src << "    mat4 skin = getBoneMatrix(j.x) * a_weights0.x\n";
            src << "              + getBoneMatrix(j.y) * a_weights0.y\n";
            src << "              + getBoneMatrix(j.z) * a_weights0.z\n";
            src << "              + getBoneMatrix(j.w) * a_weights0.w;\n";
            src << "    mat3 skinMat3 = mat3(skin);\n";
        }
    } else if (cpuSkin) {
        src << "    ivec4 j = ivec4(a_joints0);\n";
        src << "    mat4 skin = a_weights0.x * u_skinMatrix[j.x]\n";
        src << "              + a_weights0.y * u_skinMatrix[j.y]\n";
        src << "              + a_weights0.z * u_skinMatrix[j.z]\n";
        src << "              + a_weights0.w * u_skinMatrix[j.w];\n";
        src << "    mat4 model = u_model * skin;\n";
    } else {
        src << "    mat4 model = u_model;\n";
    }

    // World position
    if (gpuBoneTex) {
        src << "    vec4 worldPos = model * (skin * vec4(a_position, 1.0));\n";
    } else {
        src << "    vec4 worldPos = model * vec4(a_position, 1.0);\n";
    }

    if (!isDepthOnly(key) || key.alphaTest())
        src << "    v_worldPos = worldPos.xyz;\n";

    // Normal
    if (!isDepthOnly(key)) {
        if (gpuBoneTex)
            src << "    v_normal = normalize(modelMat3 * skinMat3 * a_normal);\n";
        else if (cpuSkin)
            src << "    v_normal = normalize(u_normalMat * mat3(skin) * a_normal);\n";
        else if (isInstanced(key))
            src << "    v_normal = normalize(modelMat3 * a_normal);\n";
        else
            src << "    v_normal = normalize(u_normalMat * a_normal);\n";
        src << "    v_uv = a_uv0;\n";
        src << "    v_color = a_color0;\n";
    } else if (key.alphaTest()) {
        src << "    v_uv = a_uv0;\n";
    }

    if (!isDepthOnly(key) && isInstanced(key))
        src << "    v_instanceColor = i_color;\n";

    // Shadow coords (only for depth-alpha now — see needsShadowVaryings)
    if (needsShadowVaryings(key)) {
        src << "    vec4 shadowWorldPos = worldPos;\n";
        if (!isDepthOnly(key))
            src << ShaderChunks::kShadowNormalOffset;
        src << "    v_lightSpacePos = u_lightVP * shadowWorldPos;\n";
    }

    // Tangent
    if (key.normalMap()) {
        src << "    vec3 T;\n";
        if (gpuBoneTex)
            src << "    T = normalize(modelMat3 * skinMat3 * a_tangent.xyz);\n";
        else if (cpuSkin)
            src << "    T = normalize(u_normalMat * mat3(skin) * a_tangent.xyz);\n";
        else if (isInstanced(key))
            src << "    T = normalize(modelMat3 * a_tangent.xyz);\n";
        else
            src << "    T = normalize(u_normalMat * a_tangent.xyz);\n";
        src << "    T = normalize(T - dot(T, v_normal) * v_normal);\n";
        src << "    v_tangent = vec4(T, a_tangent.w);\n";
    }

    src << "    gl_Position = u_viewProj * worldPos;\n";
    src << "}\n";

    return src.str();
}

// =========================================================================
//  Fragment shader main() (v3 — CSM shadow evaluation)
// =========================================================================

std::string ShaderAssembler::generateFS_Main(const VariantKey& key) {
    std::ostringstream src;

    src << "\nout vec4 fragColor;\n\n";

    if (!isDepthOnly(key)) {
        src << ShaderChunks::kGammaEncode;
        src << "\nuniform float u_linearOutput;\n";
    }

    // [v3 CSM] Generate CSM shadow functions for shadow-receive forward shaders
    if (key.shadowReceive() && !isDepthOnly(key)) {
        src << ShaderChunks::kShadowCSM;
        src << "\n";
    }

    src << "void main() {\n";

    if (isDepthOnly(key)) {
        if (key.alphaTest()) {
            src << "    float alpha = texture(u_albedo, v_uv).a;\n";
            src << "    if (alpha < u_alphaCutoff) discard;\n";
        }
    } else {
        src << "    vec4 albedo = texture(u_albedo, v_uv) * u_baseColor;\n";
        if (isInstanced(key))
            src << "    albedo *= v_instanceColor;\n";
        if (key.alphaTest())
            src << "    if (albedo.a < u_alphaCutoff) discard;\n";

        if (key.normalMap())
            src << ShaderChunks::kNormalMapApplyV2;
        else
            src << "    vec3 N = normalize(v_normal);\n";

        if (isForwardLit(key)) {
            // 1. Blinn-Phong lighting → outputs linearColor
            src << ShaderChunks::kBlinnPhong;

            // 2. [v3 CSM] Shadow modulation via cascaded shadow maps
            if (key.shadowReceive()) {
                src << R"(
    {
        float _csm_count = u_cascadeCount;
        if (_csm_count > 1.5) {
            vec3 _csm_worldPos = v_worldPos + v_normal * u_shadowNormalBias;
            float _csm_shadow = ShadowCSM(_csm_worldPos);
            vec3 _csm_ambientPart = albedo.rgb * u_ambient;
            // Fix 2: Blend shadows in LINEAR space, before gamma encoding
            linearColor = _csm_ambientPart + (linearColor - _csm_ambientPart) * _csm_shadow;
        }
    }
)";
            }

            // 3. Final output: skip gamma when PostFX will handle it (u_linearOutput=1)
            // Add emissive (HDR glow) for Bloom extraction — emissive values > 1.0 produce bloom
            src << "    linearColor += u_emissive;\n";
            src << "    fragColor = vec4(u_linearOutput > 0.5 ? linearColor : ApplyGammaEncode(linearColor), albedo.a);\n";
        } else {
            src << "    fragColor = albedo * v_color;\n";
        }
    }

    src << "}\n";
    return src.str();
}

// =========================================================================
//  Full shader builders (unchanged from v2)
// =========================================================================

std::string ShaderAssembler::buildVertexShader(const VariantKey& key) {
    std::ostringstream src;
    src << "#version 300 es\n";
    src << "precision highp float;\n";
    src << "precision highp sampler2D;\n\n";
    src << generateUniformBlocks(key) << "\n";
    src << generateAttributes_VS(key) << "\n";
    src << generateVaryings_VS(key) << "\n";
    src << generateVS_Main(key);
    return src.str();
}

std::string ShaderAssembler::buildFragmentShader(const VariantKey& key) {
    std::ostringstream src;
    src << "#version 300 es\n";
    src << "precision highp float;\n";
    src << "precision highp sampler2D;\n\n";
    src << generateUniformBlocks(key) << "\n";
    src << generateVaryings_FS(key) << "\n";
    src << generateSamplers_FS(key) << "\n";
    src << generateFS_Main(key);
    return src.str();
}

} // namespace spt3d
