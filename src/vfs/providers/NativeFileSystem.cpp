#include "NativeFileSystem.h"
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>

namespace spt3d {
    NativeFileSystemProvider::NativeFileSystemProvider(const std::string &rootPath)
        : m_rootPath(rootPath) {
#ifndef __EMSCRIPTEN__
        startThread();
#endif
    }

    NativeFileSystemProvider::~NativeFileSystemProvider() {
#ifndef __EMSCRIPTEN__
        stopThread();
#endif
    }

#ifndef __EMSCRIPTEN__
    void NativeFileSystemProvider::startThread() {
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

    void NativeFileSystemProvider::stopThread() {
        m_running = false;
        m_tasks.close();
        if (m_thread.joinable()) {
            m_thread.join();
        }
    }
#endif

    void NativeFileSystemProvider::processTask(std::function<void()> task) {
#ifdef __EMSCRIPTEN__
        task();
#else
        m_tasks.push(std::move(task));
#endif
    }

    std::string NativeFileSystemProvider::resolvePath(const std::string &path) {
        std::filesystem::path fullPath = std::filesystem::path(m_rootPath) / path;
        return fullPath.string();
    }

    uint64_t NativeFileSystemProvider::read(const std::string &path, FsResultCallback cb) {
        uint64_t id = ++m_nextId;
        std::string fullPath = resolvePath(path);

        processTask([id, fullPath, cb, this]() {
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (m_cancelled.count(id) > 0) {
                    m_cancelled.erase(id);
                    return;
                }
            }

            FsResult result;
            result.id = id;

            std::ifstream file(fullPath, std::ios::binary | std::ios::ate);
            if (!file.is_open()) {
                result.success = false;
                result.error = "Failed to open file: " + fullPath;
                std::cerr << "[NativeFS] ERROR: " << result.error << std::endl;
                if (cb)
                    cb(std::move(result));
                return;
            }

            std::streamsize size = file.tellg();
            file.seekg(0, std::ios::beg);

            result.data.resize(size);
            if (file.read(reinterpret_cast<char *>(result.data.data()), size)) {
                result.success = true;
            } else {
                result.success = false;
                result.error = "Failed to read file: " + fullPath;
                std::cerr << "[NativeFS] ERROR: " << result.error << std::endl;
            }

            if (cb)
                cb(std::move(result));
        });

        return id;
    }

    uint64_t NativeFileSystemProvider::write(const std::string &path, const uint8_t *data, size_t size,
                                             WriteResultCallback cb) {
        uint64_t id = ++m_nextId;
        std::string fullPath = resolvePath(path);

        std::vector<uint8_t> dataCopy(data, data + size);
        processTask([id, fullPath, dataCopy, cb, this]() mutable {
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (m_cancelled.count(id) > 0) {
                    m_cancelled.erase(id);
                    return;
                }
            }

            WriteResult result;
            result.id = id;

            std::filesystem::path p(fullPath);
            std::filesystem::create_directories(p.parent_path());

            std::ofstream file(fullPath, std::ios::binary);
            if (!file.is_open()) {
                result.success = false;
                result.error = "Failed to create file: " + fullPath;
                if (cb)
                    cb(std::move(result));
                return;
            }

            if (file.write(reinterpret_cast<const char *>(dataCopy.data()), dataCopy.size())) {
                result.success = true;
            } else {
                result.success = false;
                result.error = "Failed to write file: " + fullPath;
            }

            if (cb)
                cb(std::move(result));
        });

        return id;
    }

    void NativeFileSystemProvider::cancel(uint64_t id) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (id == 0) {
            m_cancelled.clear();
        } else {
            m_cancelled.insert(id);
        }
    }
} // namespace spt3d
