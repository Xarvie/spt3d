#include "ResourceRegistry.h"
#include <iostream>

namespace spt3d {
    ResourceRegistry::ResourceRegistry() { m_slots.resize(1024); }

    ResourceRegistry::~ResourceRegistry() {
    }

    ResHandle ResourceRegistry::allocate(ResType type, const std::string &path) {
        std::lock_guard<std::mutex> lock(m_mutex);

        uint16_t idx = allocateSlot();
        if (idx == 0xFFFF) {
            return ResHandle::Invalid();
        }

        ResourceEntry &entry = m_slots[idx];
        entry.type = type;
        entry.state = ResState::Empty;
        entry.logicPath = path;
        entry.refCount.store(1);
        entry.cpuData.reset();
        entry.memoryUsage = 0;
        entry.gpuHandle = 0;
        entry.error.clear();

        return ResHandle::Make(idx, entry.generation, entry.tag);
    }

    void ResourceRegistry::addRef(ResHandle h) {
        // [CRITICAL] Must use try_to_lock, NOT lock_guard or blocking unique_lock.
        // Engine::shutdown() calls clearAll() which holds m_mutex, then later
        // SDL_Quit() destroys audio threads (WASAPI callback on Thread-6).
        // If a ResRef lives in an audio thread's stack, its destructor calls
        // release()/addRef() → blocking lock → DEADLOCK with main thread.
        // try_to_lock returns immediately if m_mutex is held; the ref-count
        // skip is safe because shutdown is about to destroy everything anyway.
        std::unique_lock<std::mutex> lock(m_mutex, std::try_to_lock);
        if (!lock.owns_lock()) return;
        auto *entry = getEntryUnsafe(h);
        if (entry) {
            entry->refCount.fetch_add(1, std::memory_order_relaxed);
        }
    }

    void ResourceRegistry::release(ResHandle h) {
        // [CRITICAL] Must use try_to_lock — same deadlock reason as addRef().
        // DO NOT change back to std::lock_guard or blocking lock.
        // See addRef() comment for full explanation of the WASAPI-thread
        // deadlock scenario during Engine::shutdown().
        std::unique_lock<std::mutex> lock(m_mutex, std::try_to_lock);
        if (!lock.owns_lock()) return;
        auto *entry = getEntryUnsafe(h);
        if (entry) {
            int32_t current = entry->refCount.load(std::memory_order_relaxed);
            if (current > 0) {
                if (entry->refCount.fetch_sub(1, std::memory_order_acq_rel) <= 1) {
                    entry->state = ResState::Released;
                }
            }
        }
    }

    int32_t ResourceRegistry::refCount(ResHandle h) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto *entry = getEntryUnsafe(h);
        return entry ? entry->refCount.load(std::memory_order_relaxed) : 0;
    }

    void ResourceRegistry::setState(ResHandle h, ResState state) {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto *entry = getEntryUnsafe(h);
        if (entry)
            entry->state = state;
    }

    ResState ResourceRegistry::getState(ResHandle h) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto *entry = getEntryUnsafe(h);
        return entry ? entry->state : ResState::Empty;
    }

    void ResourceRegistry::setError(ResHandle h, const std::string &err) {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto *entry = getEntryUnsafe(h);
        if (entry)
            entry->error = err;
    }

    std::string ResourceRegistry::getError(ResHandle h) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto *entry = getEntryUnsafe(h);
        return entry ? entry->error : "";
    }

    void ResourceRegistry::setTag(ResHandle h, uint8_t tag) {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto *entry = getEntryUnsafe(h);
        if (entry)
            entry->tag = tag;
    }

    uint8_t ResourceRegistry::getTag(ResHandle h) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto *entry = getEntryUnsafe(h);
        return entry ? entry->tag : 0;
    }

    void ResourceRegistry::setGpuHandle(ResHandle h, uint32_t gpuHandle) {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto *entry = getEntryUnsafe(h);
        if (entry)
            entry->gpuHandle = gpuHandle;
    }

    uint32_t ResourceRegistry::getGpuHandle(ResHandle h) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto *entry = getEntryUnsafe(h);
        return entry ? entry->gpuHandle : 0;
    }

    bool ResourceRegistry::isValid(ResHandle h) const { return validateHandle(h); }

    bool ResourceRegistry::isReady(ResHandle h) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto *entry = getEntryUnsafe(h);
        if (!entry)
            return false;
        return entry->state == ResState::Ready || entry->state == ResState::GpuReady;
    }

    size_t ResourceRegistry::garbageCollect(std::vector<GpuCleanupInfo> &gpuCleanupInfos) {
        std::vector<std::any> deferred;
        size_t freed = 0;
        {
            std::lock_guard<std::mutex> lock(m_mutex);

            for (size_t i = 1; i < m_slots.size(); ++i) {
                ResourceEntry &entry = m_slots[i];
                if (entry.type != ResType::Invalid && entry.state == ResState::Released &&
                    entry.refCount.load(std::memory_order_relaxed) <= 0) {
                    if (entry.gpuHandle != 0) {
                        gpuCleanupInfos.push_back({entry.type, entry.gpuHandle});
                    }

                    deferred.push_back(std::move(entry.cpuData));
                    freeSlot(static_cast<uint16_t>(i));
                    freed++;
                }
            }
        }
        // destroy cpuData after releasing m_mutex to prevent recursive lock
        return freed;
    }

    size_t ResourceRegistry::unloadByTag(uint8_t tag) {
        std::lock_guard<std::mutex> lock(m_mutex);
        size_t count = 0;

        for (size_t i = 1; i < m_slots.size(); ++i) {
            ResourceEntry &entry = m_slots[i];
            if (entry.type != ResType::Invalid && entry.tag == tag) {
                entry.state = ResState::Released;
                count++;
            }
        }

        return count;
    }

    bool ResourceRegistry::unload(ResHandle h) {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto *entry = getEntryUnsafe(h);
        if (!entry)
            return false;
        entry->state = ResState::Released;
        return true;
    }

    size_t ResourceRegistry::resourceCount() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        size_t count = 0;
        for (const auto &entry: m_slots) {
            if (entry.type != ResType::Invalid)
                count++;
        }
        return count;
    }

    size_t ResourceRegistry::memoryUsage() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        size_t total = 0;
        for (const auto &entry: m_slots) {
            total += entry.memoryUsage;
        }
        return total;
    }

    void ResourceRegistry::printDebugInfo() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        size_t count = 0;
        size_t totalMem = 0;
        for (const auto &entry: m_slots) {
            if (entry.type != ResType::Invalid) {
                count++;
                totalMem += entry.memoryUsage;
            }
        }
        std::cout << "[ResourceRegistry] " << count << " resources, " << totalMem
                << " bytes" << std::endl;
    }

    ResType ResourceRegistry::getType(ResHandle h) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto *entry = getEntryUnsafe(h);
        return entry ? entry->type : ResType::Invalid;
    }

    bool ResourceRegistry::getGpuHandleIfType(ResHandle h, ResType expectedType, uint32_t &outGpuHandle) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto *entry = getEntryUnsafe(h);
        if (!entry || entry->type != expectedType)
            return false;
        outGpuHandle = entry->gpuHandle;
        return true;
    }

    bool ResourceRegistry::getOrCreateGpuHandle(ResHandle h, ResType expectedType, uint32_t &inOutGpuHandle) {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto *entry = getEntryUnsafe(h);
        if (!entry || entry->type != expectedType)
            return false;
        if (entry->gpuHandle != 0) {
            inOutGpuHandle = entry->gpuHandle;
            return true;
        }
        entry->gpuHandle = inOutGpuHandle;
        return true;
    }

    void ResourceRegistry::setGpuHandleAtomic(ResHandle h, uint32_t gpuHandle) {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto *entry = getEntryUnsafe(h);
        if (entry)
            entry->gpuHandle = gpuHandle;
    }

    uint16_t ResourceRegistry::allocateSlot() {
        if (!m_freeList.empty()) {
            uint16_t idx = m_freeList.back();
            m_freeList.pop_back();
            return idx;
        }

        for (size_t i = 1; i < m_slots.size(); ++i) {
            if (m_slots[i].type == ResType::Invalid) {
                return static_cast<uint16_t>(i);
            }
        }

        uint16_t idx = static_cast<uint16_t>(m_slots.size());
        m_slots.emplace_back();
        return idx;
    }

    void ResourceRegistry::freeSlot(uint16_t index) {
        ResourceEntry &entry = m_slots[index];
        entry.type = ResType::Invalid;
        entry.state = ResState::Empty;
        entry.logicPath.clear();
        entry.error.clear();
        // cpuData must be destroyed by the caller AFTER releasing m_mutex
        // to avoid recursive lock if the data's destructor calls release()
        entry.cpuData = {};
        entry.memoryUsage = 0;
        entry.gpuHandle = 0;
        entry.refCount.store(0);
        entry.generation = (entry.generation + 1) & 0xFF;
        m_freeList.push_back(index);
    }

    bool ResourceRegistry::validateHandle(ResHandle h) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return validateHandleUnsafe(h);
    }

    ResourceEntry *ResourceRegistry::getEntryUnsafe(ResHandle h) {
        if (!h.Valid())
            return nullptr;

        uint16_t idx = h.Index();
        if (idx >= m_slots.size())
            return nullptr;

        ResourceEntry &entry = m_slots[idx];
        if (entry.type == ResType::Invalid)
            return nullptr;
        if (entry.generation != h.Generation())
            return nullptr;

        return &entry;
    }

    const ResourceEntry *ResourceRegistry::getEntryUnsafe(ResHandle h) const {
        if (!h.Valid())
            return nullptr;

        uint16_t idx = h.Index();
        if (idx >= m_slots.size())
            return nullptr;

        const ResourceEntry &entry = m_slots[idx];
        if (entry.type == ResType::Invalid)
            return nullptr;
        if (entry.generation != h.Generation())
            return nullptr;

        return &entry;
    }

    bool ResourceRegistry::validateHandleUnsafe(ResHandle h) const {
        if (!h.Valid())
            return false;

        uint16_t idx = h.Index();
        if (idx >= m_slots.size())
            return false;

        const ResourceEntry &entry = m_slots[idx];
        if (entry.type == ResType::Invalid)
            return false;
        if (entry.generation != h.Generation())
            return false;

        return true;
    }
} // namespace spt3d
