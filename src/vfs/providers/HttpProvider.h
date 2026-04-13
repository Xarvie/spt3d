#pragma once

#include "../IFileSystemProvider.h"
#include <atomic>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace spt3d {
    struct HttpConfig {
        std::string baseUrl;
        std::unordered_map<std::string, std::string> headers;
        int timeoutMs = 30000;
        int maxRetries = 3;
    };

    class HttpProvider : public IFileSystemProvider {
    public:
        explicit HttpProvider(const HttpConfig &config = {});

        ~HttpProvider() override;

        const char *scheme() const override { return "http"; }

        uint64_t read(const std::string &path, FsResultCallback cb) override;

        uint64_t write(const std::string &path, const uint8_t *data, size_t size,
                       WriteResultCallback cb) override;

        void cancel(uint64_t id) override;

        void setBaseUrl(const std::string &url);

        void setHeader(const std::string &key, const std::string &value);

        void setTimeout(int timeoutMs);

        void setMaxRetries(int retries);

    private:
        HttpConfig m_config;
        std::atomic<uint64_t> m_nextId{1};
        std::unordered_set<uint64_t> m_cancelled;
        std::mutex m_mutex;

        std::string buildUrl(const std::string &path) const;

#if defined(__WXGAME__)
        void readWxGame(uint64_t id, const std::string &url, FsResultCallback cb);
#elif defined(__EMSCRIPTEN__)
        void readEmscripten(uint64_t id, const std::string &url, FsResultCallback cb);
#else
        void readNative(uint64_t id, const std::string &url, FsResultCallback cb);
#endif
    };
} // namespace spt3d
