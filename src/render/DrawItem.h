// spt3d/src/render/DrawItem.h — DrawItem + DrawList (frame command buffer)
// [THREAD: main] — Single-threaded access, no synchronization needed.
//
// v2 changes (from review):
//   - Radix sort now operates on SortEntry (12 bytes) instead of
//     moving entire DrawItems (~300 bytes). This eliminates the
//     cache-thrashing problem of shuffling large structs.
//   - DrawItems stay in insertion order; the sorted SortEntry array
//     provides an indirection layer for the flush loop.
//   - 2D batch items are no longer pre-merged at push time. They
//     enter the DrawList as normal DrawItems and get sorted/merged
//     during flush (via the sort key's material hash grouping).
//
// Memory impact:
//   Old: 2000 items × 800 bytes × 8 passes = 12.2 MB shuffled
//   New: 2000 items × 12 bytes × 8 passes  = 187 KB shuffled
//   DrawItems (2000 × ~300 bytes = 600 KB) are never moved.
//
// Flush iteration:
//   for (uint32_t i = 0; i < sortedCount; ++i) {
//       const DrawItem& item = m_items[m_sorted[i].index];
//       // ... draw ...
//   }
#pragma once

#include "../Handle.h"
#include "../Types.h"
#include "Material.h"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>

namespace spt3d {

// =========================================================================
//  DrawItem — one draw call's worth of data (~300 bytes after Material v2)
// =========================================================================

struct DrawItem {
    // --- Geometry ---
    MeshHandle  mesh;
    uint32_t    subMeshIndex = UINT32_MAX;  // UINT32_MAX = draw entire mesh

    // --- Appearance ---
    Material    material;

    // --- Transform ---
    Mat4        transform = Mat4(1.0f);

    // --- Skinning (optional, zero-copy pointer) ---
    const Mat4* skinMatrices    = nullptr;
    uint32_t    skinMatrixCount = 0;

    // --- Instancing ---
    uint32_t    instanceCount = 1;
    uint32_t    instanceOffset = 0;  // Offset in global instance buffer

    // --- Draw range override ---
    uint32_t    indexOffset = 0;
    uint32_t    indexCount  = 0;

    // --- Submission order (for 2D/Overlay draw-order preservation) ---
    // Set automatically by DrawList::add(). Used in sort key for
    // Overlay/2D queues where painter's algorithm (submission order)
    // must take priority over material batching.
    uint32_t    submissionOrder = 0;

    // -----------------------------------------------------------------
    //  Constructors
    // -----------------------------------------------------------------

    DrawItem() = default;

    DrawItem(MeshHandle m, const Material& mat, const Mat4& xform)
        : mesh(m), material(mat), transform(xform) {}

    DrawItem(MeshHandle m, uint32_t subIdx, const Material& mat, const Mat4& xform)
        : mesh(m), subMeshIndex(subIdx), material(mat), transform(xform) {}
};

// =========================================================================
//  SortEntry — lightweight key+index for cache-friendly radix sort
//
//  12 bytes. The radix sort moves only these, never the DrawItems.
// =========================================================================

struct SortEntry {
    uint64_t key;
    uint32_t index;
};

// On 64-bit platforms, uint64_t requires 8-byte alignment, so the compiler
// adds 4 bytes of padding after `index`. 16 bytes is actually cache-friendly:
// exactly 4 entries per 64-byte cache line, no straddling.
static_assert(sizeof(SortEntry) == 16 || sizeof(SortEntry) == 12,
              "SortEntry must be 12 or 16 bytes depending on platform alignment");

// =========================================================================
//  DrawList — frame command buffer with indirect sorted access
// =========================================================================

class DrawList {
public:
    DrawList() {
        m_items.reserve(256);
        m_sorted.reserve(256);
    }

    explicit DrawList(uint32_t reserveCount) {
        m_items.reserve(reserveCount);
        m_sorted.reserve(reserveCount);
    }

    // -----------------------------------------------------------------
    //  Submit phase
    // -----------------------------------------------------------------

    uint32_t add(const DrawItem& item) {
        uint32_t idx = static_cast<uint32_t>(m_items.size());
        m_items.push_back(item);
        m_items.back().submissionOrder = idx;
        return idx;
    }

    uint32_t add(DrawItem&& item) {
        uint32_t idx = static_cast<uint32_t>(m_items.size());
        item.submissionOrder = idx;
        m_items.push_back(std::move(item));
        return idx;
    }

    void addBatch(const DrawItem* items, uint32_t count) {
        uint32_t base = static_cast<uint32_t>(m_items.size());
        m_items.insert(m_items.end(), items, items + count);
        for (uint32_t i = 0; i < count; ++i) {
            m_items[base + i].submissionOrder = base + i;
        }
    }

    DrawItem& operator[](uint32_t index) { return m_items[index]; }
    const DrawItem& operator[](uint32_t index) const { return m_items[index]; }

    // -----------------------------------------------------------------
    //  Sort key computation
    // -----------------------------------------------------------------

    /// Internal: unified projection-depth sort key computation.
    void computeSortKeysInternal(const Vec3& cameraPos, const Vec3& cameraForward,
                                  float nearClip, float farClip) {
        const uint32_t n = static_cast<uint32_t>(m_items.size());
        m_sorted.resize(n);

        float range = farClip - nearClip;
        bool hasRange = (range > 0.0f);

        for (uint32_t i = 0; i < n; ++i) {
            auto& item = m_items[i];
            Vec3 objPos = Vec3(item.transform[3]);
            float dist = glm::dot(objPos - cameraPos, cameraForward);
            float normalizedDepth = hasRange
                ? glm::clamp((dist - nearClip) / range, 0.0f, 1.0f)
                : 0.0f;

            m_sorted[i].key   = item.material.sortKey(normalizedDepth, item.submissionOrder);
            m_sorted[i].index = i;
        }
    }

    /// Compute sort keys only for items matching a specific pass index,
    /// using that pass's camera for depth. Non-matching items get
    /// UINT64_MAX so they sort to the end and are skipped during flush.
    void computeSortKeysForPass(uint8_t passIndex,
                                const Vec3& cameraPos,
                                const Vec3& cameraForward,
                                float nearClip, float farClip,
                                uint8_t minQueue = 0, uint8_t maxQueue = 255) {
        const uint32_t n = static_cast<uint32_t>(m_items.size());
        m_sorted.resize(n);

        float range = farClip - nearClip;
        bool hasRange = (range > 0.0f);

        for (uint32_t i = 0; i < n; ++i) {
            auto& item = m_items[i];

            if (item.material.passIndex != passIndex) {
                m_sorted[i].key   = UINT64_MAX;
                m_sorted[i].index = i;
                continue;
            }

            uint8_t q = item.material.renderQueue;
            if (q < minQueue || q > maxQueue) {
                m_sorted[i].key   = UINT64_MAX;
                m_sorted[i].index = i;
                continue;
            }

            // [fix] Use projected depth (dot product with camera forward)
            // instead of Euclidean distance. Euclidean distance creates
            // "spherical depth" which causes sorting errors at wide FOV —
            // objects at screen edges appear further than center objects
            // on the same plane, causing transparent surface flickering.
            Vec3 objPos = Vec3(item.transform[3]);
            float dist = glm::dot(objPos - cameraPos, cameraForward);
            float normalizedDepth = hasRange
                ? glm::clamp((dist - nearClip) / range, 0.0f, 1.0f)
                : 0.0f;

            m_sorted[i].key   = item.material.sortKey(normalizedDepth, item.submissionOrder);
            m_sorted[i].index = i;
        }
    }

    /// Compute sort keys for a 2D pass (all depth = 0, order-preserving).
    void computeSortKeysForPass2D(uint8_t passIndex) {
        const uint32_t n = static_cast<uint32_t>(m_items.size());
        m_sorted.resize(n);
        for (uint32_t i = 0; i < n; ++i) {
            auto& item = m_items[i];
            if (item.material.passIndex != passIndex) {
                m_sorted[i].key   = UINT64_MAX;
                m_sorted[i].index = i;
            } else {
                m_sorted[i].key   = item.material.sortKey(0.0f, item.submissionOrder);
                m_sorted[i].index = i;
            }
        }
    }

    // -----------------------------------------------------------------
    //  Sorting (operates on SortEntry only — DrawItems stay put)
    // -----------------------------------------------------------------

    void sort() {
        if (m_sorted.size() < 2) return;

        if (m_sorted.size() < 64) {
            std::sort(m_sorted.begin(), m_sorted.end(),
                [](const SortEntry& a, const SortEntry& b) {
                    return a.key < b.key;
                });
            return;
        }

        radixSort();
    }

    // -----------------------------------------------------------------
    //  Sorted access (for flush loop)
    // -----------------------------------------------------------------

    /// Number of items.
    uint32_t count() const { return static_cast<uint32_t>(m_items.size()); }
    bool empty() const { return m_items.empty(); }

    /// Number of sorted entries (same as count() after computeSortKeys).
    uint32_t sortedCount() const { return static_cast<uint32_t>(m_sorted.size()); }

    /// Get the i-th item in sorted order.
    const DrawItem& sortedItem(uint32_t i) const { return m_items[m_sorted[i].index]; }
    DrawItem& sortedItem(uint32_t i) { return m_items[m_sorted[i].index]; }

    /// Get the sort key of the i-th sorted entry.
    uint64_t sortedKey(uint32_t i) const { return m_sorted[i].key; }

    /// Raw sorted array access (for advanced iteration).
    const SortEntry* sortedData() const { return m_sorted.data(); }

    /// Raw item array access.
    const DrawItem* data() const { return m_items.data(); }
    DrawItem* data() { return m_items.data(); }

    // -----------------------------------------------------------------

    // -----------------------------------------------------------------
    //  Lifetime
    // -----------------------------------------------------------------

    void clear() {
        m_items.clear();
        m_sorted.clear();
    }

    void reset() {
        m_items.clear();
        m_sorted.clear();
        m_scratch.clear();
        // NOTE: Do NOT call shrink_to_fit() here.
        // Game engine containers should only grow, never shrink — calling
        // shrink_to_fit() in a per-frame path causes allocation churn:
        // frame N frees capacity, frame N+1 re-allocates it.
        // Use reserve() at init time to set the high-water mark.
    }

    void reserve(uint32_t capacity) {
        m_items.reserve(capacity);
        m_sorted.reserve(capacity);
    }

    size_t memoryUsage() const {
        return m_items.capacity() * sizeof(DrawItem)
             + m_sorted.capacity() * sizeof(SortEntry)
             + m_scratch.capacity() * sizeof(SortEntry);
    }

private:
    std::vector<DrawItem>  m_items;
    std::vector<SortEntry> m_sorted;
    std::vector<SortEntry> m_scratch;

    // -----------------------------------------------------------------
    //  Radix sort on SortEntry (12 bytes per element, 8 passes)
    //
    //  2000 items: 2000 × 12 × 8 = 187 KB shuffled.
    //  Fits entirely in L2 cache on mobile SoCs.
    // -----------------------------------------------------------------

    void radixSort() {
        const size_t n = m_sorted.size();
        m_scratch.resize(n);

        SortEntry* src = m_sorted.data();
        SortEntry* dst = m_scratch.data();

        for (int byteIdx = 0; byteIdx < 8; ++byteIdx) {
            int shift = byteIdx * 8;

            // Count
            uint32_t counts[256] = {};
            for (size_t i = 0; i < n; ++i) {
                uint8_t k = static_cast<uint8_t>((src[i].key >> shift) & 0xFF);
                counts[k]++;
            }

            // Prefix sum
            uint32_t offsets[256];
            offsets[0] = 0;
            for (int i = 1; i < 256; ++i) {
                offsets[i] = offsets[i - 1] + counts[i - 1];
            }

            // Scatter (12-byte moves, not 800-byte moves)
            for (size_t i = 0; i < n; ++i) {
                uint8_t k = static_cast<uint8_t>((src[i].key >> shift) & 0xFF);
                dst[offsets[k]++] = src[i];
            }

            std::swap(src, dst);
        }

        // After 8 passes (even), src always points back to m_sorted.data().
        // The original if-branch was dead code (mathematically unreachable).
        assert(src == m_sorted.data() && "Radix sort: unexpected pointer state after even passes");
    }
};

} // namespace spt3d