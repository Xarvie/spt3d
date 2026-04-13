// spt3d/src/render/PostFXShaderAssembler.cpp — PostFX shader variant assembly
#include "PostFXShaderAssembler.h"
#include "PostFXShaderChunks.h"
#include "GPUDevice.h"
#include "ShaderDesc.h"

namespace spt3d {

std::unordered_map<uint8_t, PostFXShaderAssembler::CacheEntry> PostFXShaderAssembler::s_cache;

ShaderHandle PostFXShaderAssembler::assemble(GPUDevice* device, PostFXVariant variant) {
    if (!device) return kNullShader;

    uint8_t key = static_cast<uint8_t>(variant);
    auto it = s_cache.find(key);
    if (it != s_cache.end()) {
        return it->second.handle;
    }

    ShaderDesc desc;
    desc.name = "PostFX";

    switch (variant) {
        case PostFXVariant::Blit:
            desc.name = "PostFX_Blit";
            break;
        case PostFXVariant::Composite:
            desc.name = "PostFX_Composite";
            break;
        case PostFXVariant::BloomThreshold:
            desc.name = "PostFX_BloomThreshold";
            break;
        case PostFXVariant::BloomDownsample:
            desc.name = "PostFX_BloomDownsample";
            break;
        case PostFXVariant::BloomUpsample:
            desc.name = "PostFX_BloomUpsample";
            break;
        case PostFXVariant::BloomComposite:
            desc.name = "PostFX_BloomComposite";
            break;
        case PostFXVariant::FXAA:
            desc.name = "PostFX_FXAA";
            break;
        default:
            Log(LogLvl::Error, "[PostFXShaderAssembler] Unknown variant: %d", (int)variant);
            return kNullShader;
    }

    desc.vertexSource = PostFXShaderChunks::kFullscreenVS;
    desc.fragmentSource = buildFragmentShader(variant);

    if (desc.vertexSource.empty() || desc.fragmentSource.empty()) {
        Log(LogLvl::Error, "[PostFXShaderAssembler] Failed to build shader source for %s", desc.name.c_str());
        return kNullShader;
    }

    ShaderHandle handle = device->createShader(desc);
    if (!handle.Valid()) {
        Log(LogLvl::Error, "[PostFXShaderAssembler] Failed to compile shader: %s", desc.name.c_str());
        return kNullShader;
    }

    CacheEntry entry;
    entry.handle = handle;
    s_cache[key] = std::move(entry);

    Log(LogLvl::Info, "[PostFXShaderAssembler] Compiled: %s", desc.name.c_str());

    return handle;
}

void PostFXShaderAssembler::clearCache(GPUDevice* device) {
    if (device) {
        for (auto& [key, entry] : s_cache) {
            if (entry.handle.Valid()) {
                device->destroyShader(entry.handle);
            }
        }
    }
    s_cache.clear();
}

uint32_t PostFXShaderAssembler::cacheSize() {
    return static_cast<uint32_t>(s_cache.size());
}

std::string PostFXShaderAssembler::buildFragmentShader(PostFXVariant variant) {
    switch (variant) {
        case PostFXVariant::Blit:
            return
                "#version 300 es\n"
                "precision highp float;\n"
                "precision highp sampler2D;\n"
                "\n"
                "in vec2 v_uv;\n"
                "\n"
                "uniform sampler2D u_sceneColor;\n"
                "\n"
                "out vec4 fragColor;\n"
                "\n"
                "void main() {\n"
                "    fragColor = texture(u_sceneColor, v_uv);\n"
                "}\n";

        case PostFXVariant::Composite:
            return std::string(PostFXShaderChunks::kCompositeFS);

        case PostFXVariant::BloomThreshold:
            return std::string(PostFXShaderChunks::kBloomThresholdFS);

        case PostFXVariant::BloomDownsample:
            return std::string(PostFXShaderChunks::kBloomDownsampleFS);

        case PostFXVariant::BloomUpsample:
            return std::string(PostFXShaderChunks::kBloomUpsampleFS);

        case PostFXVariant::BloomComposite:
            return std::string(PostFXShaderChunks::kBloomCompositeFS);

        case PostFXVariant::FXAA:
            return std::string(PostFXShaderChunks::kFXAAFS);

        default:
            return "";
    }
}

} // namespace spt3d
