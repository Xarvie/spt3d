#pragma once

#include "../IFileSystemProvider.h"
#include "LayeredProvider.h"
#include <memory>
#include <string>

namespace spt3d {
    struct AssetsConfig {
        std::string packagePath;
        std::string cachePath;
        std::string cdnBaseUrl;
        bool enableCache = true;
        bool enableCDN = false;
    };

    class AssetsProvider : public IFileSystemProvider {
    public:
        AssetsProvider();

        explicit AssetsProvider(const AssetsConfig &config);

        ~AssetsProvider() override;

        const char *scheme() const override { return "assets"; }

        void setPackagePath(const std::string &path);

        void setCachePath(const std::string &path);

        void setCDNBaseUrl(const std::string &url);

        void enableCache(bool enable);

        void enableCDN(bool enable);

        uint64_t read(const std::string &path, FsResultCallback cb) override;

        uint64_t write(const std::string &path, const uint8_t *data, size_t size,
                       WriteResultCallback cb) override;

        void cancel(uint64_t id) override;

    private:
        void rebuildLayers();

        std::unique_ptr<LayeredProvider> m_layers;
        AssetsConfig m_config;
        std::atomic<uint64_t> m_nextId{1};
    };
} // namespace spt3d
