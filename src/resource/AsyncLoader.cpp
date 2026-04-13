#include "AsyncLoader.h"
#include "ResourceRegistry.h"
#include <algorithm>

namespace spt3d {
    AsyncLoader::AsyncLoader(ResourceRegistry &registry) : m_registry(registry) {
    }

    AsyncLoader::~AsyncLoader() { cancelAll(); }

    void AsyncLoader::registerDeserializer(ResType type, DeserializeFunc func) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_deserializers[type] = std::move(func);
    }

    std::string AsyncLoader::normalizePath(const std::string &path) {
        std::string result = path;
        std::replace(result.begin(), result.end(), '\\', '/');
        return result;
    }

    ResHandle AsyncLoader::requestLoad(ResType type, const std::string &path,
                                       LoadTask::GenericCallback callback) {
        std::string normPath = normalizePath(path);
        PathKey key{type, normPath};

        std::lock_guard<std::mutex> lock(m_mutex);

        auto it = m_pathMap.find(key);
        if (it != m_pathMap.end()) {
            ResHandle h = it->second;
            if (!m_registry.isValid(h)) {
                m_pathMap.erase(it);
            } else {
                ResState st = m_registry.getState(h);

                if (st == ResState::Ready || st == ResState::GpuReady) {
                    if (callback) {
                        m_pendingCallbacks.push_back([callback, h]() { callback(h, true, ""); });
                    }
                } else if (st == ResState::Failed) {
                    if (callback) {
                        std::string err = m_registry.getError(h);
                        m_pendingCallbacks.push_back([callback, h, err]() { callback(h, false, err); });
                    }
                } else {
                    auto taskIt = m_tasks.find(h.value);
                    if (taskIt != m_tasks.end() && callback) {
                        taskIt->second->callbacks.push_back(std::move(callback));
                    }
                }

                m_registry.addRef(h);
                return h;
            }
        }

        ResHandle h = m_registry.allocate(type, normPath);
        m_pathMap[key] = h;

        auto task = std::make_unique<LoadTask>();
        task->handle = h;
        task->path = normPath;
        task->type = type;
        if (callback) {
            task->callbacks.push_back(std::move(callback));
        }

        m_registry.setState(h, ResState::Loading);

        ResHandle capturedHandle = h;
        task->vfsReadId = VirtualFileSystem::Instance().read(
            normPath, [this, capturedHandle](const uint8_t *data, size_t size, bool success) {
                ParsePayload payload;
                payload.handle = capturedHandle;
                payload.vfsSuccess = success;
                if (success && data && size > 0) {
                    payload.rawData.assign(data, data + size);
                } else {
                    payload.vfsError = "VFS read failed";
                }
                m_parseQueue.push(std::move(payload));
            });

        m_tasks[h.value] = std::move(task);
        return h;
    }

    void AsyncLoader::addCallback(ResHandle h, LoadTask::GenericCallback callback) {
        if (!callback)
            return;

        std::lock_guard<std::mutex> lock(m_mutex);

        ResState st = m_registry.getState(h);
        if (st == ResState::Ready || st == ResState::GpuReady) {
            m_pendingCallbacks.push_back([callback, h]() { callback(h, true, ""); });
        } else if (st == ResState::Failed) {
            std::string err = m_registry.getError(h);
            m_pendingCallbacks.push_back([callback, h, err]() { callback(h, false, err); });
        } else {
            auto taskIt = m_tasks.find(h.value);
            if (taskIt != m_tasks.end()) {
                taskIt->second->callbacks.push_back(std::move(callback));
            }
        }
    }

    void AsyncLoader::cancel(ResHandle h) {
        std::lock_guard<std::mutex> lock(m_mutex);

        auto it = m_tasks.find(h.value);
        if (it != m_tasks.end()) {
            uint64_t vfsReadId = it->second->vfsReadId;
            ResType type = it->second->type;
            std::string path = it->second->path;

            VirtualFileSystem::Instance().cancel(vfsReadId);
            m_tasks.erase(it);

            PathKey key{type, path};
            m_pathMap.erase(key);

            m_registry.setState(h, ResState::Failed);
            m_registry.setError(h, "Load cancelled");
        }
    }

    void AsyncLoader::cancelAll() {
        std::lock_guard<std::mutex> lock(m_mutex);

        for (auto &pair: m_tasks) {
            VirtualFileSystem::Instance().cancel(pair.second->vfsReadId);
            m_registry.setState(pair.second->handle, ResState::Failed);
            m_registry.setError(pair.second->handle, "Load cancelled");
        }
        m_tasks.clear();
        m_pathMap.clear();
    }

    void AsyncLoader::processCompleted() {
        std::vector<ParsePayload> payloads;
        m_parseQueue.drainTo(payloads);

        std::vector<std::function<void()>> callbacksToRun;

        {
            std::lock_guard<std::mutex> lock(m_mutex);

            for (auto &payload: payloads) {
                auto taskIt = m_tasks.find(payload.handle.value);
                if (taskIt == m_tasks.end())
                    continue;

                LoadTask &task = *taskIt->second;

                if (!payload.vfsSuccess) {
                    m_registry.setState(payload.handle, ResState::Failed);
                    m_registry.setError(payload.handle, payload.vfsError);
                } else {
                    m_registry.setState(payload.handle, ResState::Parsing);

                    auto deserIt = m_deserializers.find(task.type);
                    if (deserIt == m_deserializers.end()) {
                        m_registry.setState(payload.handle, ResState::Failed);
                        m_registry.setError(payload.handle, "No deserializer for type");
                    } else {
                        std::string error;
                        auto data = deserIt->second(payload.rawData.data(), payload.rawData.size(), error);

                        if (data) {
                            m_registry.setCpuData<void>(payload.handle, std::move(data));
                            m_registry.setState(payload.handle, ResState::Ready);
                        } else {
                            m_registry.setState(payload.handle, ResState::Failed);
                            m_registry.setError(payload.handle, error);
                        }
                    }
                }

                ResState finalState = m_registry.getState(payload.handle);
                bool success = (finalState == ResState::Ready);
                std::string err = success ? "" : m_registry.getError(payload.handle);

                for (auto &cb: task.callbacks) {
                    callbacksToRun.push_back(
                        [cb, handle = payload.handle, success, err]() { cb(handle, success, err); });
                }
                task.callbacks.clear();
                m_tasks.erase(taskIt);
            }

            std::swap(callbacksToRun, m_pendingCallbacks);
        }

        for (auto &cb: callbacksToRun) {
            cb();
        }
    }

    ResHandle AsyncLoader::findByPath(ResType type, const std::string &path) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        PathKey key{type, normalizePath(path)};
        auto it = m_pathMap.find(key);
        return it != m_pathMap.end() ? it->second : ResHandle::Invalid();
    }
} // namespace spt3d
