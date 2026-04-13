// spt3d/Handle.h — GPU resource handles + handle allocator
// [THREAD: main] — Single-threaded access, no synchronization needed.
//
// Design:
//   Bits [15:0]  = index into GPUDevice's slot map (max 65535 resources per type)
//   Bits [23:16] = generation counter (detects use-after-free, wraps at 255)
//   Bits [31:24] = tag (user-defined grouping for batch operations)
//
// Handle allocation flow (single-threaded):
//   1. Main thread calls HandleAllocator::allocate() → gets a valid handle immediately.
//   2. Main thread creates GPU resource, maps handle → GL ID.
//   3. Handle can be used in DrawItem / MaterialSnapshot right away.
#pragma once

#include <cstdint>
#include <utility>
#include <vector>

namespace spt3d {
    namespace detail {
        // Generic handle with type safety via tag template parameter.
        // All handles have identical layout; the template just prevents mixing types.
        template<typename Tag>
        struct HandleT {
            uint32_t value = 0;

            uint16_t Index() const { return static_cast<uint16_t>(value & 0xFFFF); }

            uint8_t Generation() const { return static_cast<uint8_t>((value >> 16) & 0xFF); }

            uint8_t UserTag() const { return static_cast<uint8_t>((value >> 24) & 0xFF); }

            bool Valid() const { return value != 0; }

            explicit operator bool() const { return value != 0; }

            bool operator==(HandleT o) const { return value == o.value; }

            bool operator!=(HandleT o) const { return value != o.value; }

            static HandleT Make(uint16_t idx, uint8_t gen, uint8_t tag = 0) {
                return HandleT{
                    (static_cast<uint32_t>(tag) << 24) | (static_cast<uint32_t>(gen) << 16) |
                    static_cast<uint32_t>(idx)
                };
            }
        };

        // Tag types for compile-time handle safety
        struct MeshTag {
        };

        struct TexTag {
        };

        struct ShaderTag {
        };

        struct RTTag {
        };

        struct SkeletonTag {
        };

        struct AnimationTag {
        };

        struct MaterialTag {
        };

        struct UBOTag {
        };
    } // namespace detail

    // =========================================================================
    //  Public handle types
    // =========================================================================

    using MeshHandle = detail::HandleT<detail::MeshTag>;
    using TexHandle = detail::HandleT<detail::TexTag>;
    using ShaderHandle = detail::HandleT<detail::ShaderTag>;
    using RTHandle = detail::HandleT<detail::RTTag>;
    using SkeletonHandle = detail::HandleT<detail::SkeletonTag>;
    using AnimationHandle = detail::HandleT<detail::AnimationTag>;
    using MaterialHandle = detail::HandleT<detail::MaterialTag>;

    // Invalid sentinel (all types, value == 0)
    inline constexpr MeshHandle kNullMesh{};
    inline constexpr TexHandle kNullTex{};
    inline constexpr ShaderHandle kNullShader{};
    inline constexpr RTHandle kNullRT{};
    inline constexpr SkeletonHandle kNullSkeleton{};
    inline constexpr AnimationHandle kNullAnimation{};
    inline constexpr MaterialHandle kNullMaterial{};

    // =========================================================================
    //  HandleAllocator — handle ID generator
    //  [THREAD: main] — Single-threaded access, no synchronization needed.
    //
    //  The main thread calls allocate() to mint a handle BEFORE creating
    //  a GPU resource. The handle is usable immediately (e.g. in DrawItem).
    //
    //  Index 0 is reserved for null. Generation is always 1 for newly
    //  allocated handles. On destruction+recreation at the same index,
    //  GPUDevice bumps the generation in its internal SlotMap.
    // =========================================================================

    template<typename Tag>
    class HandleAllocator {
    public:
        detail::HandleT<Tag> allocate(uint8_t userTag = 0) noexcept {
            uint16_t idx;
            uint8_t gen = 1;
            if (!m_freeList.empty()) {
                auto &entry = m_freeList.back();
                idx = entry.first;
                gen = static_cast<uint8_t>(entry.second + 1);
                m_freeList.pop_back();
            } else {
                idx = m_nextIndex++;
            }
            return detail::HandleT<Tag>::Make(idx, gen, userTag);
        }

        void recycle(uint16_t idx, uint8_t gen) noexcept {
            m_freeList.emplace_back(idx, gen);
        }

        uint16_t allocated() const noexcept {
            return m_nextIndex - 1;
        }

        void reset() noexcept {
            m_nextIndex = 1;
            m_freeList.clear();
        }

    private:
        uint16_t m_nextIndex = 1;
        std::vector<std::pair<uint16_t, uint8_t> > m_freeList;
    };

    // Convenience aliases
    using MeshHandleAlloc = HandleAllocator<detail::MeshTag>;
    using TexHandleAlloc = HandleAllocator<detail::TexTag>;
    using ShaderHandleAlloc = HandleAllocator<detail::ShaderTag>;
    using RTHandleAlloc = HandleAllocator<detail::RTTag>;
    using SkeletonHandleAlloc = HandleAllocator<detail::SkeletonTag>;
    using AnimationHandleAlloc = HandleAllocator<detail::AnimationTag>;
    using MaterialHandleAlloc = HandleAllocator<detail::MaterialTag>;
    using UBOHandleAlloc = HandleAllocator<detail::UBOTag>;

    // =========================================================================
    //  SlotMap — generic handle→object mapping (used by GPUDevice internally)
    //
    //  Not exposed in the public API; defined here so both GPUDevice.h and
    //  unit tests can include it without circular dependencies.
    //
    //  Supports two modes:
    //    insert(obj)          — self-allocates index (pre-registration on render thread)
    //    insertAt(handle,obj) — places obj at a pre-allocated index (async creation)
    // =========================================================================

    template<typename T>
    class SlotMap {
    public:
        struct Slot {
            T obj{};
            uint8_t generation = 1; // starts at 1 so handle gen=0 is always stale
            bool occupied = false;
        };

        /// Insert an object; returns a raw handle value (index | gen<<16).
        uint32_t insert(T obj) {
            uint16_t idx;
            if (!m_freeList.empty()) {
                idx = m_freeList.back();
                m_freeList.pop_back();
            } else {
                idx = static_cast<uint16_t>(m_slots.size());
                m_slots.push_back(Slot{});
            }
            auto &slot = m_slots[idx];
            slot.obj = std::move(obj);
            slot.occupied = true;
            return static_cast<uint32_t>(idx) | (static_cast<uint32_t>(slot.generation) << 16);
        }

        /// Insert at a pre-allocated handle index (from HandleAllocator).
        /// Grows the slot array if needed. Returns true on success.
        bool insertAt(uint32_t handle, T obj) {
            const uint16_t idx = static_cast<uint16_t>(handle & 0xFFFF);
            const uint8_t gen = static_cast<uint8_t>((handle >> 16) & 0xFF);

            // Grow if needed
            while (idx >= m_slots.size()) {
                m_slots.push_back(Slot{});
            }

            auto &slot = m_slots[idx];
            if (slot.occupied)
                return false; // already occupied — stale or duplicate

            slot.obj = std::move(obj);
            slot.generation = gen;
            slot.occupied = true;
            return true;
        }

        /// Retrieve by handle value. Returns nullptr if generation mismatch or out-of-range.
        T *get(uint32_t handle) {
            const uint16_t idx = static_cast<uint16_t>(handle & 0xFFFF);
            const uint8_t gen = static_cast<uint8_t>((handle >> 16) & 0xFF);
            if (idx >= m_slots.size())
                return nullptr;
            auto &slot = m_slots[idx];
            if (!slot.occupied || slot.generation != gen)
                return nullptr;
            return &slot.obj;
        }

        const T *get(uint32_t handle) const { return const_cast<SlotMap *>(this)->get(handle); }

        /// Remove by handle value. Increments generation so stale handles are rejected.
        /// Returns the new generation value (for recycling).
        uint8_t remove(uint32_t handle) {
            const uint16_t idx = static_cast<uint16_t>(handle & 0xFFFF);
            const uint8_t gen = static_cast<uint8_t>((handle >> 16) & 0xFF);
            if (idx >= m_slots.size())
                return 0;
            auto &slot = m_slots[idx];
            if (!slot.occupied || slot.generation != gen)
                return 0;
            slot.obj = T{};
            slot.occupied = false;
            slot.generation++;
            m_freeList.push_back(idx);
            return slot.generation;
        }

        bool isValid(uint32_t handle) const { return get(handle) != nullptr; }

        std::size_t size() const { return m_slots.size() - m_freeList.size(); }

        std::size_t capacity() const { return m_slots.size(); }

        /// Iterate all occupied slots (for bulk cleanup on shutdown).
        template<typename Fn>
        void forEach(Fn &&fn) {
            for (auto &slot: m_slots) {
                if (slot.occupied)
                    fn(slot.obj);
            }
        }

    private:
        std::vector<Slot> m_slots;
        std::vector<uint16_t> m_freeList;
    };
} // namespace spt3d
