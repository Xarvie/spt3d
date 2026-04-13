#include "LayeredProvider.h"
#include <algorithm>
#include <iostream>

namespace spt3d {
    LayeredProvider::LayeredProvider() = default;

    LayeredProvider::~LayeredProvider() = default;

    void LayeredProvider::addLayer(std::unique_ptr<IFileSystemProvider> provider, int priority) {
        std::lock_guard<std::mutex> lock(m_mutex);
        IFileSystemProvider *ptr = provider.get();
        m_ownedProviders.push_back(std::move(provider));
        m_layers.push_back({ptr, priority});
        std::sort(m_layers.begin(), m_layers.end());
    }

    void LayeredProvider::removeLayer(IFileSystemProvider *provider) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_layers.erase(std::remove_if(m_layers.begin(), m_layers.end(),
                                      [provider](const Layer &l) { return l.provider == provider; }),
                       m_layers.end());
        m_ownedProviders.erase(std::remove_if(m_ownedProviders.begin(), m_ownedProviders.end(),
                                              [provider](const std::unique_ptr<IFileSystemProvider> &p) {
                                                  return p.get() == provider;
                                              }),
                               m_ownedProviders.end());
    }

    void LayeredProvider::clearLayers() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_layers.clear();
        m_ownedProviders.clear();
    }

    size_t LayeredProvider::layerCount() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_layers.size();
    }

    std::vector<LayeredProvider::Layer> LayeredProvider::getSortedLayers() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_layers;
    }

    uint64_t LayeredProvider::read(const std::string &path, FsResultCallback cb) {
        auto layers = getSortedLayers();

        if (layers.empty()) {
            if (cb) {
                FsResult result;
                result.id = ++m_nextId;
                result.success = false;
                result.error = "No layers configured";
                cb(std::move(result));
            }
            return 0;
        }

        struct ReadState {
            std::atomic<size_t> currentLayer{0};
            std::atomic<bool> completed{false};
            uint64_t id;
            std::string path;
            std::vector<Layer> layers;
            FsResultCallback callback;
        };

        auto state = std::make_shared<ReadState>();
        state->id = ++m_nextId;
        state->path = path;
        state->layers = std::move(layers);
        state->callback = cb;

        std::function<void()> tryNextLayer;
        tryNextLayer = [state, &tryNextLayer]() {
            size_t idx = state->currentLayer.fetch_add(1);
            if (idx >= state->layers.size() || state->completed.load()) {
                if (idx >= state->layers.size() && !state->completed.load()) {
                    if (state->callback) {
                        FsResult result;
                        result.id = state->id;
                        result.success = false;
                        result.error = "File not found in any layer: " + state->path;
                        state->callback(std::move(result));
                    }
                }
                return;
            }

            auto &layer = state->layers[idx];
            layer.provider->read(state->path, [state, &tryNextLayer](FsResult result) {
                if (result.success) {
                    state->completed = true;
                    if (state->callback) {
                        state->callback(std::move(result));
                    }
                } else {
                    tryNextLayer();
                }
            });
        };

        tryNextLayer();

        return state->id;
    }

    uint64_t LayeredProvider::write(const std::string &path, const uint8_t *data, size_t size,
                                    WriteResultCallback cb) {
        auto layers = getSortedLayers();

        if (layers.empty()) {
            if (cb) {
                WriteResult result;
                result.id = ++m_nextId;
                result.success = false;
                result.error = "No layers configured";
                cb(std::move(result));
            }
            return 0;
        }

        return layers[0].provider->write(path, data, size, cb);
    }

    void LayeredProvider::cancel(uint64_t id) {
        auto layers = getSortedLayers();
        for (auto &layer: layers) {
            layer.provider->cancel(id);
        }
    }
} // namespace spt3d
