#pragma once

#include "../core/ThreadSafeQueue.h"
#include "../vfs/VirtualFileSystem.h"
#include "LoadResult.h"
#include "ResHandle.h"

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace spt3d {
    class ResourceRegistry;

    using DeserializeFunc =
    std::function<std::shared_ptr<void>(const uint8_t *data, size_t size, std::string &outError)>;

    struct ParsePayload {
        ResHandle handle;
        bool vfsSuccess = false;
        std::string vfsError;
        std::vector<uint8_t> rawData;
    };

    struct LoadTask {
        ResHandle handle;
        std::string path;
        ResType type = ResType::Invalid;
        uint64_t vfsReadId = 0;

        using GenericCallback =
        std::function<void(ResHandle handle, bool success, const std::string &error)>;
        std::vector<GenericCallback> callbacks;
    };

    class AsyncLoader {
    public:
        AsyncLoader(ResourceRegistry &registry);

        ~AsyncLoader();

        AsyncLoader(const AsyncLoader &) = delete;

        AsyncLoader &operator=(const AsyncLoader &) = delete;

        void registerDeserializer(ResType type, DeserializeFunc func);

        ResHandle requestLoad(ResType type, const std::string &path,
                              LoadTask::GenericCallback callback = {});

        void addCallback(ResHandle h, LoadTask::GenericCallback callback);

        void cancel(ResHandle h);

        void cancelAll();

        void processCompleted();

        ResHandle findByPath(ResType type, const std::string &path) const;

    private:
        ResourceRegistry &m_registry;

        struct PathKey {
            ResType type;
            std::string path;

            bool operator==(const PathKey &o) const { return type == o.type && path == o.path; }
        };

        struct PathKeyHash {
            size_t operator()(const PathKey &k) const {
                size_t h1 = std::hash<uint8_t>{}(static_cast<uint8_t>(k.type));
                size_t h2 = std::hash<std::string>{}(k.path);
                return h1 ^ (h2 << 1);
            }
        };

        mutable std::mutex m_mutex;
        std::unordered_map<PathKey, ResHandle, PathKeyHash> m_pathMap;
        std::unordered_map<uint32_t, std::unique_ptr<LoadTask> > m_tasks;
        std::unordered_map<ResType, DeserializeFunc> m_deserializers;
        std::vector<std::function<void()> > m_pendingCallbacks;

        ThreadSafeQueue<ParsePayload> m_parseQueue;

        static std::string normalizePath(const std::string &path);

        void onVfsComplete(ResHandle handle, const uint8_t *data, size_t size, bool success);
    };
} // namespace spt3d
