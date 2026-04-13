#include "PackProvider.h"
#include <algorithm>
#include <functional>
#include <iostream>

namespace spt3d {
    PackProvider::PackProvider(const std::string &packPath) : m_packPath(packPath) {
#ifndef __EMSCRIPTEN__
        startThread();
#endif
    }

    PackProvider::~PackProvider() {
#ifndef __EMSCRIPTEN__
        stopThread();
#endif
        close();
    }

#ifndef __EMSCRIPTEN__
    void PackProvider::startThread() {
        m_running = true;
        m_thread = std::thread([this]() {
            std::vector<std::function<void()> > tasks;
            while (m_running) {
                tasks.clear();
                m_tasks.drainTo(tasks);
                for (auto &task: tasks) {
                    task();
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
    }

    void PackProvider::stopThread() {
        m_running = false;
        m_tasks.close();
        if (m_thread.joinable()) {
            m_thread.join();
        }
    }
#endif

    void PackProvider::processTask(std::function<void()> task) {
#ifdef __EMSCRIPTEN__
        task();
#else
        m_tasks.push(std::move(task));
#endif
    }

    uint32_t PackProvider::hashPath(const std::string &path) const {
        uint32_t hash = 5381;
        for (char c: path) {
            hash = ((hash << 5) + hash) + static_cast<uint8_t>(c);
        }
        return hash;
    }

    bool PackProvider::open() {
        std::lock_guard<std::mutex> lock(m_mutex);

        if (m_isOpen)
            return true;

        m_file.open(m_packPath, std::ios::binary);
        if (!m_file.is_open()) {
            std::cerr << "[PackProvider] Failed to open pack file: " << m_packPath << std::endl;
            return false;
        }

        PackFileHeader header;
        m_file.read(reinterpret_cast<char *>(&header), sizeof(header));

        if (header.magic != 0x4B505453) {
            std::cerr << "[PackProvider] Invalid pack file magic: " << std::hex << header.magic
                    << std::endl;
            m_file.close();
            return false;
        }

        if (!loadToc()) {
            std::cerr << "[PackProvider] Failed to load TOC" << std::endl;
            m_file.close();
            return false;
        }

        m_isOpen = true;
        std::cout << "[PackProvider] Opened pack file: " << m_packPath
                << ", entries: " << m_entries.size() << std::endl;
        return true;
    }

    bool PackProvider::loadToc() {
        m_file.seekg(0, std::ios::end);
        std::streampos fileSize = m_file.tellg();

        PackFileHeader header;
        m_file.seekg(0);
        m_file.read(reinterpret_cast<char *>(&header), sizeof(header));

        m_file.seekg(header.tocOffset);

        std::vector<char> tocData(header.tocSize);
        m_file.read(tocData.data(), header.tocSize);

        size_t stringTableOffset = header.entryCount * sizeof(PackEntryHeader);

        for (uint32_t i = 0; i < header.entryCount; ++i) {
            PackEntryHeader entryHeader;
            memcpy(&entryHeader, tocData.data() + i * sizeof(PackEntryHeader), sizeof(PackEntryHeader));

            PackEntry entry;
            entry.dataOffset = entryHeader.dataOffset;
            entry.dataSize = entryHeader.dataSize;
            entry.uncompressedSize = entryHeader.uncompressedSize;
            entry.compression = static_cast<PackCompression>(entryHeader.compression);

            if (entryHeader.pathOffset + entryHeader.pathLength <= header.tocSize) {
                entry.path.assign(tocData.data() + stringTableOffset + entryHeader.pathOffset,
                                  entryHeader.pathLength);
            }

            m_entries[entryHeader.pathHash] = entry;
            m_pathToHash[entry.path] = entryHeader.pathHash;
        }

        return true;
    }

    void PackProvider::close() {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_file.is_open()) {
            m_file.close();
        }
        m_isOpen = false;
        m_entries.clear();
        m_pathToHash.clear();
    }

    bool PackProvider::hasFile(const std::string &path) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_pathToHash.find(path) != m_pathToHash.end();
    }

    std::vector<std::string> PackProvider::listFiles() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        std::vector<std::string> files;
        files.reserve(m_pathToHash.size());
        for (const auto &pair: m_pathToHash) {
            files.push_back(pair.first);
        }
        return files;
    }

    bool PackProvider::decompressData(const std::vector<uint8_t> &compressed,
                                      std::vector<uint8_t> &uncompressed, PackCompression compression) {
        if (compression == PackCompression::None) {
            uncompressed = compressed;
            return true;
        }

#ifdef SPT3D_USE_ZSTD
        if (compression == PackCompression::Zstd) {
            size_t result = ZSTD_decompress(uncompressed.data(), uncompressed.size(), compressed.data(),
                                            compressed.size());
            if (ZSTD_isError(result)) {
                return false;
            }
            return true;
        }
#endif

        std::cerr << "[PackProvider] Compression not supported" << std::endl;
        return false;
    }

    uint64_t PackProvider::read(const std::string &path, FsResultCallback cb) {
        uint64_t id = ++m_nextId;

        processTask([id, path, cb, this]() {
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (m_cancelled.count(id) > 0) {
                    m_cancelled.erase(id);
                    return;
                }
            }

            FsResult result;
            result.id = id;

            uint32_t hash = hashPath(path);

            std::lock_guard<std::mutex> lock(m_mutex);

            auto it = m_entries.find(hash);
            if (it == m_entries.end()) {
                result.success = false;
                result.error = "File not found in pack: " + path;
                std::cerr << "[PackProvider] " << result.error << std::endl;
                if (cb)
                    cb(std::move(result));
                return;
            }

            const PackEntry &entry = it->second;

            m_file.seekg(entry.dataOffset);
            std::vector<uint8_t> data(entry.dataSize);
            m_file.read(reinterpret_cast<char *>(data.data()), entry.dataSize);

            if (!m_file) {
                result.success = false;
                result.error = "Failed to read data from pack: " + path;
                if (cb)
                    cb(std::move(result));
                return;
            }

            if (entry.compression != PackCompression::None) {
                std::vector<uint8_t> uncompressed(entry.uncompressedSize);
                if (!decompressData(data, uncompressed, entry.compression)) {
                    result.success = false;
                    result.error = "Failed to decompress: " + path;
                    if (cb)
                        cb(std::move(result));
                    return;
                }
                result.data = std::move(uncompressed);
            } else {
                result.data = std::move(data);
            }

            result.success = true;
            if (cb)
                cb(std::move(result));
        });

        return id;
    }

    uint64_t PackProvider::write(const std::string &path, const uint8_t *data, size_t size,
                                 WriteResultCallback cb) {
        if (cb) {
            WriteResult result;
            result.id = ++m_nextId;
            result.success = false;
            result.error = "PackProvider does not support write operations";
            cb(std::move(result));
        }
        return 0;
    }

    void PackProvider::cancel(uint64_t id) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (id == 0) {
            m_cancelled.clear();
        } else {
            m_cancelled.insert(id);
        }
    }
} // namespace spt3d
