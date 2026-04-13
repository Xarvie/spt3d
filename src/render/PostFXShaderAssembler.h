// spt3d/src/render/PostFXShaderAssembler.h — Assembles PostFX shader variants
// [THREAD: main] — Single-threaded access, no synchronization needed.
//
// Design:
//   Follows the same pattern as ShaderAssembler but for PostFX shaders.
//   Each PostFXVariant produces a unique compiled shader (VS + FS).
//   Results are cached so identical variants are compiled only once.
//
// Usage:
//   ShaderHandle blitShader = PostFXShaderAssembler::assemble(device, PostFXVariant::Blit);
//   ShaderHandle compositeShader = PostFXShaderAssembler::assemble(device, PostFXVariant::Composite);
//   // ... bind shader, draw fullscreen triangle ...
//   PostFXShaderAssembler::clearCache();  // on shutdown
#pragma once

#include "../Handle.h"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace spt3d {

class GPUDevice;

// =========================================================================
//  PostFX variant types
// =========================================================================

enum class PostFXVariant : uint8_t {
    Blit = 0,              // Passthrough blit (no effects) — Phase 1
    Composite = 1,         // Tone Map + Vignette + Color Grade + Film Grain — Phase 2

    // Bloom shaders — Phase 3
    BloomThreshold = 2,    // Extract bright pixels (threshold) → half-res RT
    BloomDownsample = 3,   // Kawase blur downsample (4-tap)
    BloomUpsample = 4,     // Kawase blur upsample (tent filter + additive blend)
    BloomComposite = 5,    // Composite: scene + bloom * intensity

    // Anti-aliasing — Phase 4
    FXAA = 6,              // FXAA 3.11 Quality 12 (luma-based edge detection)

    Count
};

// =========================================================================
//  PostFXShaderAssembler — generates and caches PostFX shader programs
// =========================================================================

class PostFXShaderAssembler {
public:
    /// Assemble (or retrieve from cache) a PostFX shader for the given variant.
    /// @param device  GPU device used for shader compilation.
    /// @param variant PostFX variant descriptor.
    /// @return        Shader handle (kNullShader on failure).
    static ShaderHandle assemble(GPUDevice* device, PostFXVariant variant);

    /// Clear all cached shaders and destroy GPU resources.
    /// @param device  GPU device used for shader destruction.
    static void clearCache(GPUDevice* device);

    /// Return number of currently cached variants (for debugging/stats).
    static uint32_t cacheSize();

private:
    static std::string buildFragmentShader(PostFXVariant variant);

    struct CacheEntry {
        ShaderHandle handle;
    };

    static std::unordered_map<uint8_t, CacheEntry> s_cache;
};

} // namespace spt3d
