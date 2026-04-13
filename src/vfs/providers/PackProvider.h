#pragma once

#include "../IFileSystemProvider.h"
#include "../core/ThreadSafeQueue.h"
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifndef __EMSCRIPTEN__
#include <thread>
#endif

namespace spt3d {
    enum class PackCompression : uint8_t { None = 0, Zstd = 1 };

    struct PackFileHeader {
        uint32_t magic = 0x4B505453;
        uint32_t version = 1;
        uint32_t entryCount = 0;
        uint32_t tocSize = 0;
        uint64_t tocOffset = 0;
    };

    struct PackEntryHeader {
        uint32_t pathHash = 0;
        uint32_t pathOffset = 0;
        uint16_t pathLength = 0;
        uint16_t compression = 0;
        uint64_t dataOffset = 0;
        uint32_t dataSize = 0;
        uint32_t uncompressedSize = 0;
    };

    struct PackEntry {
        std::string path;
        uint64_t dataOffset = 0;
        uint32_t dataSize = 0;
        uint32_t uncompressedSize = 0;
        PackCompression compression = PackCompression::None;
    };

    class PackProvider : public IFileSystemProvider {
    public:
        explicit PackProvider(const std::string &packPath);

        ~PackProvider() override;

        const char *scheme() const override { return "pack"; }

        uint64_t read(const std::string &path, FsResultCallback cb) override;

        uint64_t write(const std::string &path, const uint8_t *data, size_t size,
                       WriteResultCallback cb) override;

        void cancel(uint64_t id) override;

        bool open();

        void close();

        bool isOpen() const { return m_isOpen; }

        bool hasFile(const std::string &path) const;

        std::vector<std::string> listFiles() const;

    private:
        std::string m_packPath;
        mutable std::ifstream m_file;
        mutable std::mutex m_mutex;
        bool m_isOpen = false;

        std::unordered_map<uint32_t, PackEntry> m_entries;
        std::unordered_map<std::string, uint32_t> m_pathToHash;

        std::atomic<uint64_t> m_nextId{1};
        std::unordered_set<uint64_t> m_cancelled;

#ifndef __EMSCRIPTEN__
        std::thread m_thread;
        ThreadSafeQueue<std::function<void()> > m_tasks;
        std::atomic<bool> m_running{false};
#endif

        void startThread();

        void stopThread();

        void processTask(std::function<void()> task);

        uint32_t hashPath(const std::string &path) const;

        bool loadToc();

        bool decompressData(const std::vector<uint8_t> &compressed, std::vector<uint8_t> &uncompressed,
                            PackCompression compression);
    };
} // namespace spt3d
