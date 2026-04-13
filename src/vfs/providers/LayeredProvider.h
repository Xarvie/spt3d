#pragma once

#include "../IFileSystemProvider.h"
#include <memory>
#include <mutex>
#include <vector>

namespace spt3d {
    class LayeredProvider : public IFileSystemProvider {
    public:
        struct Layer {
            IFileSystemProvider *provider = nullptr;
            int priority = 0;

            bool operator<(const Layer &other) const { return priority < other.priority; }
        };

        LayeredProvider();

        ~LayeredProvider() override;

        const char *scheme() const override { return "assets"; }

        uint64_t read(const std::string &path, FsResultCallback cb) override;

        uint64_t write(const std::string &path, const uint8_t *data, size_t size,
                       WriteResultCallback cb) override;

        void cancel(uint64_t id) override;

        void addLayer(std::unique_ptr<IFileSystemProvider> provider, int priority);

        void removeLayer(IFileSystemProvider *provider);

        void clearLayers();

        size_t layerCount() const;

        std::vector<Layer> getSortedLayers() const;

    private:
        mutable std::mutex m_mutex;
        std::vector<Layer> m_layers;
        std::vector<std::unique_ptr<IFileSystemProvider> > m_ownedProviders;
        std::atomic<uint64_t> m_nextId{1};
    };
} // namespace spt3d
