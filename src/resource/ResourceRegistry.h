#pragma once

#include "ResHandle.h"
#include <any>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace spt3d {
    struct ResourceEntry {
        ResType type = ResType::Invalid;
        ResState state = ResState::Empty;
        uint8_t generation = 0;
        uint8_t tag = 0;
        std::atomic<int32_t> refCount{0};

        std::string logicPath;
        std::string error;

        std::any cpuData;
        size_t memoryUsage = 0;
        uint32_t gpuHandle = 0;

        ResourceEntry() = default;

        ResourceEntry(const ResourceEntry &other)
            : type(other.type), state(other.state), generation(other.generation), tag(other.tag),
              refCount(other.refCount.load()), logicPath(other.logicPath), error(other.error),
              cpuData(other.cpuData), memoryUsage(other.memoryUsage), gpuHandle(other.gpuHandle) {
        }

        ResourceEntry &operator=(const ResourceEntry &other) {
            if (this != &other) {
                type = other.type;
                state = other.state;
                generation = other.generation;
                tag = other.tag;
                refCount.store(other.refCount.load());
                logicPath = other.logicPath;
                error = other.error;
                cpuData = other.cpuData;
                memoryUsage = other.memoryUsage;
                gpuHandle = other.gpuHandle;
            }
            return *this;
        }

        bool isFree() const { return type == ResType::Invalid; }
    };

    struct GpuCleanupInfo {
        ResType type = ResType::Invalid;
        uint32_t gpuHandle = 0;
    };

    class ResourceRegistry {
    public:
        ResourceRegistry();

        ~ResourceRegistry();

        ResourceRegistry(const ResourceRegistry &) = delete;

        ResourceRegistry &operator=(const ResourceRegistry &) = delete;

        ResHandle allocate(ResType type, const std::string &path = {});

        void addRef(ResHandle h);

        void release(ResHandle h);

        int32_t refCount(ResHandle h) const;

        template<typename T>
        void setCpuData(ResHandle h, std::shared_ptr<T> data);

        template<typename T>
        std::shared_ptr<T> getCpuData(ResHandle h) const;

        template<typename T>
        T *getCpuDataRaw(ResHandle h) const;

        void setState(ResHandle h, ResState state);

        ResState getState(ResHandle h) const;

        void setError(ResHandle h, const std::string &err);

        std::string getError(ResHandle h) const;

        void setTag(ResHandle h, uint8_t tag);

        uint8_t getTag(ResHandle h) const;

        void setGpuHandle(ResHandle h, uint32_t gpuHandle);

        uint32_t getGpuHandle(ResHandle h) const;

        bool isValid(ResHandle h) const;

        bool isReady(ResHandle h) const;

        size_t garbageCollect(std::vector<GpuCleanupInfo> &gpuCleanupInfos);

        size_t unloadByTag(uint8_t tag);

        bool unload(ResHandle h);

        void clearAll() {
            std::vector<std::any> deferred;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_freeList.clear();
                for (auto &entry: m_slots) {
                    if (entry.type != ResType::Invalid) {
                        deferred.push_back(std::move(entry.cpuData));
                        entry.type = ResType::Invalid;
                    }
                }
                for (uint16_t i = 1; i < static_cast<uint16_t>(m_slots.size()); ++i)
                    m_freeList.push_back(i);
            }
            // destroy cpuData after releasing m_mutex to prevent recursive lock
        }

        size_t resourceCount() const;

        size_t memoryUsage() const;

        void printDebugInfo() const;

        ResType getType(ResHandle h) const;

        bool getGpuHandleIfType(ResHandle h, ResType expectedType, uint32_t &outGpuHandle) const;

        bool getOrCreateGpuHandle(ResHandle h, ResType expectedType, uint32_t &inOutGpuHandle);

        void setGpuHandleAtomic(ResHandle h, uint32_t gpuHandle);

    private:
        mutable std::mutex m_mutex;
        std::vector<ResourceEntry> m_slots;
        std::vector<uint16_t> m_freeList;

        uint16_t allocateSlot();

        void freeSlot(uint16_t index);

        bool validateHandle(ResHandle h) const;

        ResourceEntry *getEntryUnsafe(ResHandle h);

        const ResourceEntry *getEntryUnsafe(ResHandle h) const;

        bool validateHandleUnsafe(ResHandle h) const;
    };

    template<typename T>
    void ResourceRegistry::setCpuData(ResHandle h, std::shared_ptr<T> data) {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto *entry = getEntryUnsafe(h);
        if (!entry)
            return;
        entry->cpuData = std::shared_ptr<void>(std::move(data));
    }

    template<typename T>
    std::shared_ptr<T> ResourceRegistry::getCpuData(ResHandle h) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto *entry = getEntryUnsafe(h);
        if (!entry || !entry->cpuData.has_value())
            return nullptr;
        try {
            auto voidPtr = std::any_cast<std::shared_ptr<void> >(entry->cpuData);
            return std::static_pointer_cast<T>(voidPtr);
        } catch (const std::bad_any_cast &) {
            return nullptr;
        }
    }

    template<typename T>
    T *ResourceRegistry::getCpuDataRaw(ResHandle h) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto *entry = getEntryUnsafe(h);
        if (!entry || !entry->cpuData.has_value())
            return nullptr;
        try {
            auto voidPtr = std::any_cast<std::shared_ptr<void> >(entry->cpuData);
            auto sp = std::static_pointer_cast<T>(voidPtr);
            return sp.get();
        } catch (const std::bad_any_cast &) {
            return nullptr;
        }
    }
} // namespace spt3d
