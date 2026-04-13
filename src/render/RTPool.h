// spt3d/src/render/RTPool.h — Render Target pool for PostFX ping-pong
// [THREAD: main] — Single-threaded access, no synchronization needed.
//
// Design:
//   RTPool manages a small set of reusable render targets for post-processing.
//   Instead of creating/destroying RTs per effect per frame, effects acquire
//   temporary RTs from the pool and release them at the end of the PostFX chain.
//
//   Pool lifecycle:
//     1. Effects call acquire() / acquireHalf() to get a temporary RT
//     2. The RT is marked "in use" until releaseAll() is called
//     3. releaseAll() marks all RTs as available (does NOT destroy them)
//     4. gc() periodically destroys RTs that haven't been used recently
//
//   Memory efficiency:
//     - Typical pool size: 4–6 RTs (2 full-res + 2 half-res + spare)
//     - RTs are reused across frames and effects
//     - Stale RTs are reclaimed by gc() after resolution changes
#pragma once

#include "../Handle.h"
#include "../Types.h"
#include "RenderEnums.h"

#include <cstdint>
#include <vector>

namespace spt3d {

class GPUDevice;

// =========================================================================
//  RTPool — Render Target pool for PostFX
// =========================================================================

class RTPool {
public:
    RTPool() = default;
    ~RTPool() { shutdown(); }

    RTPool(const RTPool&) = delete;
    RTPool& operator=(const RTPool&) = delete;

    // -----------------------------------------------------------------
    //  Lifecycle
    // -----------------------------------------------------------------

    /// Initialize the pool. Must be called after GPUDevice::init().
    void init(GPUDevice* gpu);

    /// Destroy all pooled RTs. Safe to call multiple times.
    void shutdown();

    // -----------------------------------------------------------------
    //  RT acquisition
    // -----------------------------------------------------------------

    /// Acquire a temporary RT for this frame.
    /// The pool finds (or creates) an RT matching the requested size+format.
    /// The RT is marked "in use" until releaseAll() is called at frame end.
    ///
    /// @param width     Width in pixels
    /// @param height    Height in pixels
    /// @param colorFmt  Color attachment format (default: RGBA8)
    /// @param depthFmt  Depth/stencil format (default: D24S8)
    /// @return          RT handle (valid on success, kNullRT on failure)
    RTHandle acquire(int width, int height,
                     Fmt colorFmt = Fmt::RGBA8,
                     Fmt depthFmt = Fmt::D24S8);

    /// Acquire a half-resolution RT (dimensions = ceil(w/2), ceil(h/2)).
    /// Convenience wrapper around acquire() with halved dimensions.
    ///
    /// @param fullW     Full-resolution width
    /// @param fullH     Full-resolution height
    /// @param colorFmt  Color attachment format (default: RGBA8)
    /// @return          RT handle (valid on success, kNullRT on failure)
    RTHandle acquireHalf(int fullW, int fullH,
                         Fmt colorFmt = Fmt::RGBA8,
                         Fmt depthFmt = Fmt::D24S8);

    // -----------------------------------------------------------------
    //  Release
    // -----------------------------------------------------------------

    /// Release all RTs acquired this frame (call at end of PostFX flush).
    /// RTs are NOT destroyed — they stay in the pool for next frame's acquire().
    void releaseAll();

    // -----------------------------------------------------------------
    //  Garbage collection
    // -----------------------------------------------------------------

    /// Destroy RTs that haven't been used for N frames (call periodically).
    /// Prevents stale RTs from wasting VRAM after resolution changes.
    ///
    /// @param maxIdleFrames  Maximum frames an unused RT can survive (default: 60)
    void gc(int maxIdleFrames = 60);

    // -----------------------------------------------------------------
    //  Queries
    // -----------------------------------------------------------------

    /// Check if the pool has been initialized.
    bool isInitialized() const { return m_gpu != nullptr; }

    /// Get current number of RTs in the pool (including in-use and idle).
    uint32_t poolSize() const { return static_cast<uint32_t>(m_pool.size()); }

    /// Get number of RTs currently in-use (acquired but not released).
    uint32_t activeCount() const;

private:
    struct PoolEntry {
        RTHandle handle;
        int      width    = 0;
        int      height   = 0;
        Fmt      colorFmt = Fmt::RGBA8;
        bool     inUse    = false;
        int      idleFrames = 0;
    };

    GPUDevice*           m_gpu  = nullptr;
    std::vector<PoolEntry> m_pool;
};

} // namespace spt3d
