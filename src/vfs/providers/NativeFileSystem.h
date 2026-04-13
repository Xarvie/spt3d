#pragma once

#include "../IFileSystemProvider.h"
#include "../core/ThreadSafeQueue.h"
#include <fstream>
#include <mutex>
#include <unordered_set>

#ifndef __EMSCRIPTEN__
#include <thread>
#endif

namespace spt3d {
    class NativeFileSystemProvider : public IFileSystemProvider {
    public:
        explicit NativeFileSystemProvider(const std::string &rootPath);

        ~NativeFileSystemProvider();

        const char *scheme() const override { return "file"; }

        uint64_t read(const std::string &path, FsResultCallback cb) override;

        uint64_t write(const std::string &path, const uint8_t *data, size_t size,
                       WriteResultCallback cb) override;

        void cancel(uint64_t id) override;

    private:
        std::string m_rootPath;
        std::atomic<uint64_t> m_nextId{1};
        std::unordered_set<uint64_t> m_cancelled;
        std::mutex m_mutex;

#ifndef __EMSCRIPTEN__
        std::thread m_thread;
        ThreadSafeQueue<std::function<void()> > m_tasks;
        std::atomic<bool> m_running{false};
#endif

        void startThread();

        void stopThread();

        void processTask(std::function<void()> task);

        std::string resolvePath(const std::string &path);
    };
} // namespace spt3d
