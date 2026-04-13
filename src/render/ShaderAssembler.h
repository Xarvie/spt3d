#pragma once

#include "VariantKey.h"
#include "ShaderDesc.h"
#include "../Handle.h"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace spt3d {

class GPUDevice;

// =========================================================================
//  ShaderAssembler — generates and caches Uber Shader programs
//
//  Each unique VariantKey produces one compiled shader via assemble().
//  Generated GLSL uses UBO exclusively (no top-level uniforms except
//  sampler2D). Results are cached so identical variants are compiled
//  only once.
//
//  Usage:
//    ShaderHandle sh = ShaderAssembler::assemble(device, VariantPresets::OpaqueLit);
//    // ... bind shader, draw ...
//    ShaderAssembler::clearCache();  // on shutdown
// =========================================================================

class ShaderAssembler {
public:
    /// Assemble (or retrieve from cache) a shader for the given variant.
    /// @param device  GPU device used for shader compilation.
    /// @param key     Variant descriptor.
    static ShaderHandle assemble(GPUDevice* device, const VariantKey& key);

    /// Clear all cached shaders. Call on engine shutdown.
    static void clearCache();

    /// Return number of currently cached variants (for debugging/stats).
    static uint32_t cacheSize();

private:
    // --- GLSL generation (each returns a code string) ---

    static std::string generateUniformBlocks(const VariantKey& key);
    static std::string generateAttributes_VS(const VariantKey& key);
    static std::string generateVaryings_VS(const VariantKey& key);
    static std::string generateVaryings_FS(const VariantKey& key);
    static std::string generateSamplers_FS(const VariantKey& key);
    static std::string generateVS_Main(const VariantKey& key);
    static std::string generateFS_Main(const VariantKey& key);

    // --- Full shader assembly ---

    static std::string buildVertexShader(const VariantKey& key);
    static std::string buildFragmentShader(const VariantKey& key);

    // --- Cache ---

    struct CacheEntry {
        ShaderHandle handle;
        std::string vertexSource;
        std::string fragmentSource;
    };

    static std::unordered_map<VariantKey, CacheEntry, VariantKeyHash> s_cache;

    // --- Internal: check if a variant needs shadow varyings ---
    static bool needsShadowVaryings(const VariantKey& key);
};

} // namespace spt3d
