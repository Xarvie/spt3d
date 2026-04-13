#include "VirtualFileSystem.h"
#include <algorithm>
#include <iostream>
#include <unordered_map>

namespace spt3d {
    VirtualFileSystem &VirtualFileSystem::Instance() {
        static VirtualFileSystem instance;
        return instance;
    }

    void VirtualFileSystem::mount(const std::string &scheme,
                                  std::unique_ptr<IFileSystemProvider> provider) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_providers[scheme] = std::move(provider);
    }

    uint64_t VirtualFileSystem::read(const std::string &path, ReadCallback cb) {
        std::string scheme;
        std::string realPath = parsePath(path, scheme);

        auto *provider = getProvider(path);
        if (!provider) {
            std::cerr << "[VFS] ERROR: No provider for scheme: " << scheme << std::endl;
            if (cb) {
                FsResult result;
                result.id = ++m_nextId;
                result.success = false;
                result.error = "No provider for scheme: " + scheme; {
                    std::lock_guard<std::mutex> lock(m_mutex);
                    m_readCallbacks[result.id] = std::move(cb);
                }
                m_resultQueue.push(std::move(result));
            }
            return 0;
        }

        uint64_t vfsId = ++m_nextId;
        FsResultCallback providerCb = [this, vfsId, cb](FsResult result) {
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_readCallbacks[result.id] = cb;
                m_idMapping[result.id] = {"", vfsId};
            }
            m_resultQueue.push(std::move(result));
        };

        uint64_t providerId = provider->read(realPath, providerCb); {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_idMapping[vfsId] = {scheme, providerId};
        }

        return vfsId;
    }

    uint64_t VirtualFileSystem::write(const std::string &path, const uint8_t *data, size_t size,
                                      WriteCallback cb) {
        std::string scheme;
        std::string realPath = parsePath(path, scheme);

        auto *provider = getProvider(path);
        if (!provider) {
            if (cb) {
                cb(false, "No provider for scheme: " + scheme);
            }
            return 0;
        }

        uint64_t vfsId = ++m_nextId;
        WriteResultCallback providerCb = [this, vfsId, cb](WriteResult result) {
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_writeCallbacks[result.id] = cb;
                m_idMapping[result.id] = {"", vfsId};
            }
            m_writeResultQueue.push(std::move(result));
        };

        uint64_t providerId = provider->write(realPath, data, size, providerCb); {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_idMapping[vfsId] = {scheme, providerId};
        }

        return vfsId;
    }

    void VirtualFileSystem::cancel(uint64_t id) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_cancelled[id] = true;

        auto it = m_idMapping.find(id);
        if (it != m_idMapping.end()) {
            auto providerIt = m_providers.find(it->second.first);
            if (providerIt != m_providers.end()) {
                providerIt->second->cancel(it->second.second);
            }
            m_idMapping.erase(it);
        }
    }

    void VirtualFileSystem::cancelAll() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_cancelled.clear();
        m_idMapping.clear();

        for (auto &pair: m_providers) {
            pair.second->cancel(0);
        }
    }

    void VirtualFileSystem::processCompleted() {
        FsResult result;
        while (m_resultQueue.tryPop(result)) {
            ReadCallback cb; {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (m_cancelled.count(result.id) > 0) {
                    m_cancelled.erase(result.id);
                    m_idMapping.erase(result.id);
                    m_readCallbacks.erase(result.id);
                    continue;
                }
                auto it = m_readCallbacks.find(result.id);
                if (it != m_readCallbacks.end()) {
                    cb = std::move(it->second);
                    m_readCallbacks.erase(it);
                }
                m_idMapping.erase(result.id);
            }

            if (cb) {
                cb(result.success ? result.data.data() : nullptr, result.data.size(), result.success);
            }
        }

        WriteResult writeResult;
        while (m_writeResultQueue.tryPop(writeResult)) {
            WriteCallback cb; {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (m_cancelled.count(writeResult.id) > 0) {
                    m_cancelled.erase(writeResult.id);
                    m_idMapping.erase(writeResult.id);
                    m_writeCallbacks.erase(writeResult.id);
                    continue;
                }
                auto it = m_writeCallbacks.find(writeResult.id);
                if (it != m_writeCallbacks.end()) {
                    cb = std::move(it->second);
                    m_writeCallbacks.erase(it);
                }
                m_idMapping.erase(writeResult.id);
            }

            if (cb) {
                cb(writeResult.success, writeResult.error);
            }
        }
    }

    IFileSystemProvider *VirtualFileSystem::getProvider(const std::string &path) {
        size_t pos = path.find("://");
        if (pos == std::string::npos) {
            return nullptr;
        }

        std::string scheme = path.substr(0, pos);
        std::transform(scheme.begin(), scheme.end(), scheme.begin(), ::tolower);

        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_providers.find(scheme);
        if (it != m_providers.end()) {
            return it->second.get();
        }
        return nullptr;
    }

    std::string VirtualFileSystem::parsePath(const std::string &path, std::string &scheme) {
        size_t pos = path.find("://");
        if (pos == std::string::npos) {
            scheme = "";
            return path;
        }

        scheme = path.substr(0, pos);
        std::transform(scheme.begin(), scheme.end(), scheme.begin(), ::tolower);
        return path.substr(pos + 3);
    }
} // namespace spt3d
