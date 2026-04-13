#pragma once

#include "../core/ThreadSafeQueue.h"
#include "IFileSystemProvider.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace spt3d {
    class VirtualFileSystem {
    public:
        static VirtualFileSystem &Instance();

        void mount(const std::string &scheme, std::unique_ptr<IFileSystemProvider> provider);

        uint64_t read(const std::string &path, ReadCallback cb);

        uint64_t write(const std::string &path, const uint8_t *data, size_t size, WriteCallback cb);

        void cancel(uint64_t id);

        void cancelAll();

        void processCompleted();

    private:
        VirtualFileSystem() = default;

        ~VirtualFileSystem() = default;

        VirtualFileSystem(const VirtualFileSystem &) = delete;

        VirtualFileSystem &operator=(const VirtualFileSystem &) = delete;

        std::unordered_map<std::string, std::unique_ptr<IFileSystemProvider> > m_providers;
        ThreadSafeQueue<FsResult> m_resultQueue;
        ThreadSafeQueue<WriteResult> m_writeResultQueue;
        std::atomic<uint64_t> m_nextId{1};
        std::unordered_map<uint64_t, bool> m_cancelled;
        std::unordered_map<uint64_t, std::pair<std::string, uint64_t> > m_idMapping;
        std::unordered_map<uint64_t, ReadCallback> m_readCallbacks;
        std::unordered_map<uint64_t, WriteCallback> m_writeCallbacks;
        std::mutex m_mutex;

        IFileSystemProvider *getProvider(const std::string &path);

        std::string parsePath(const std::string &path, std::string &scheme);
    };
} // namespace spt3d
