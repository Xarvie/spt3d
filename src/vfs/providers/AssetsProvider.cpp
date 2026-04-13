#include "AssetsProvider.h"
#include "HttpProvider.h"
#include "NativeFileSystem.h"

#ifdef __WXGAME__
#include "WxFileSystem.h"
#endif

#include <iostream>

namespace spt3d {
    AssetsProvider::AssetsProvider() : m_layers(std::make_unique<LayeredProvider>()) {
    }

    AssetsProvider::AssetsProvider(const AssetsConfig &config)
        : m_layers(std::make_unique<LayeredProvider>()), m_config(config) {
        rebuildLayers();
    }

    AssetsProvider::~AssetsProvider() = default;

    void AssetsProvider::setPackagePath(const std::string &path) {
        m_config.packagePath = path;
        rebuildLayers();
    }

    void AssetsProvider::setCachePath(const std::string &path) {
        m_config.cachePath = path;
        rebuildLayers();
    }

    void AssetsProvider::setCDNBaseUrl(const std::string &url) {
        m_config.cdnBaseUrl = url;
        rebuildLayers();
    }

    void AssetsProvider::enableCache(bool enable) {
        m_config.enableCache = enable;
        rebuildLayers();
    }

    void AssetsProvider::enableCDN(bool enable) {
        m_config.enableCDN = enable;
        rebuildLayers();
    }

    void AssetsProvider::rebuildLayers() {
        m_layers = std::make_unique<LayeredProvider>();

        int priority = 100;

        if (m_config.enableCache && !m_config.cachePath.empty()) {
#ifdef __WXGAME__
            auto cacheProvider =
                    std::make_unique<WxFileSystemProvider>(WxFileSystemProvider::RootType::UserData);
            m_layers->addLayer(std::move(cacheProvider), priority);
#else
            auto cacheProvider = std::make_unique<NativeFileSystemProvider>(m_config.cachePath);
            m_layers->addLayer(std::move(cacheProvider), priority);
#endif
        }

        priority -= 10;

        if (!m_config.packagePath.empty()) {
#ifdef __WXGAME__
            auto packageProvider =
                    std::make_unique<WxFileSystemProvider>(WxFileSystemProvider::RootType::Package);
            m_layers->addLayer(std::move(packageProvider), priority);
#else
            auto packageProvider = std::make_unique<NativeFileSystemProvider>(m_config.packagePath);
            m_layers->addLayer(std::move(packageProvider), priority);
#endif
        }

        priority -= 10;

        if (m_config.enableCDN && !m_config.cdnBaseUrl.empty()) {
            HttpConfig httpConfig;
            httpConfig.baseUrl = m_config.cdnBaseUrl;
            httpConfig.timeoutMs = 30000;

            auto httpProvider = std::make_unique<HttpProvider>(httpConfig);
            m_layers->addLayer(std::move(httpProvider), priority);
        }
    }

    uint64_t AssetsProvider::read(const std::string &path, FsResultCallback cb) {
        return m_layers->read(path, cb);
    }

    uint64_t AssetsProvider::write(const std::string &path, const uint8_t *data, size_t size,
                                   WriteResultCallback cb) {
        if (cb) {
            WriteResult result;
            result.id = ++m_nextId;
            result.success = false;
            result.error = "AssetsProvider write not supported";
            cb(std::move(result));
        }
        return 0;
    }

    void AssetsProvider::cancel(uint64_t id) { m_layers->cancel(id); }
} // namespace spt3d
