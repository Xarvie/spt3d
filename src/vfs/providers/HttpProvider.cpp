#include "HttpProvider.h"
#include <fstream>
#include <iostream>
#include <thread>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#endif

namespace spt3d {
#ifdef __EMSCRIPTEN__
    namespace {
        struct PendingHttpRead {
            uint64_t id;
            FsResultCallback callback;
        };

        static std::unordered_map<uint64_t, PendingHttpRead> g_pendingHttpReads;
        static std::mutex g_pendingHttpMutex;
    }

    extern "C" {
    EMSCRIPTEN_KEEPALIVE
    void HttpProvider_OnReadComplete(uint64_t id, int success, const uint8_t *data, int size,
                                     const char *errMsg) {
        std::cout << "[HttpProvider] OnReadComplete: id=" << id << ", success=" << success
                << ", size=" << size << std::endl;

        FsResultCallback cb; {
            std::lock_guard<std::mutex> lock(g_pendingHttpMutex);
            auto it = g_pendingHttpReads.find(id);
            if (it == g_pendingHttpReads.end()) {
                std::cout << "[HttpProvider] OnReadComplete: id=" << id << " NOT FOUND!" << std::endl;
                return;
            }
            cb = std::move(it->second.callback);
            g_pendingHttpReads.erase(it);
        }

        if (cb) {
            FsResult result;
            result.id = id;
            result.success = (success != 0);
            if (success && data && size > 0) {
                result.data.assign(data, data + size);
            } else if (!success) {
                result.error = errMsg ? errMsg : "HTTP request failed";
                std::cout << "[HttpProvider] OnReadComplete ERROR: " << result.error << std::endl;
            }
            cb(std::move(result));
        }
    }
    }
#endif

    HttpProvider::HttpProvider(const HttpConfig &config) : m_config(config) {
    }

    HttpProvider::~HttpProvider() = default;

    void HttpProvider::setBaseUrl(const std::string &url) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_config.baseUrl = url;
    }

    void HttpProvider::setHeader(const std::string &key, const std::string &value) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_config.headers[key] = value;
    }

    void HttpProvider::setTimeout(int timeoutMs) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_config.timeoutMs = timeoutMs;
    }

    void HttpProvider::setMaxRetries(int retries) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_config.maxRetries = retries;
    }

    std::string HttpProvider::buildUrl(const std::string &path) const {
        if (path.find("://") != std::string::npos) {
            return path;
        }

        std::string baseUrl = m_config.baseUrl;
        if (!baseUrl.empty() && baseUrl.back() == '/') {
            baseUrl.pop_back();
        }

        std::string normalizedPath = path;
        if (!normalizedPath.empty() && normalizedPath.front() == '/') {
            normalizedPath = normalizedPath.substr(1);
        }

        return baseUrl + "/" + normalizedPath;
    }

    uint64_t HttpProvider::read(const std::string &path, FsResultCallback cb) {
        uint64_t id = ++m_nextId;
        std::string url = buildUrl(path);

        std::cout << "[HttpProvider] read: " << url << std::endl;

#if defined(__WXGAME__)
        readWxGame(id, url, cb);
#elif defined(__EMSCRIPTEN__)
        readEmscripten(id, url, cb);
#else
        readNative(id, url, cb);
#endif

        return id;
    }

    uint64_t HttpProvider::write(const std::string &path, const uint8_t *data, size_t size,
                                 WriteResultCallback cb) {
        if (cb) {
            WriteResult result;
            result.id = ++m_nextId;
            result.success = false;
            result.error = "HttpProvider write not implemented";
            cb(std::move(result));
        }
        return 0;
    }

    void HttpProvider::cancel(uint64_t id) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (id == 0) {
            m_cancelled.clear();
        } else {
            m_cancelled.insert(id);
        }
    }

#if defined(__WXGAME__)

    void HttpProvider::readWxGame(uint64_t id, const std::string &url, FsResultCallback cb) {
        std::cout << "[HttpProvider] readWxGame: id=" << id << ", url=" << url << std::endl; {
            std::lock_guard<std::mutex> lock(g_pendingHttpMutex);
            g_pendingHttpReads[id] = {id, cb};
        }

        HttpConfig configCopy; {
            std::lock_guard<std::mutex> lock(m_mutex);
            configCopy = m_config;
        }

        EM_ASM(
            {
        var id = $0;
        var url = UTF8ToString($1);
        var timeoutMs = $2;

                console.log("[HttpProvider] wx.request: id=" + id + ", url=" + url);

        if (typeof wx === 'undefined') {
                    console.log("[HttpProvider] ERROR: wx not available");
          var msg = "wx not available";
          var mLen = lengthBytesUTF8(msg) + 1;
          var mPtr = _malloc(mLen);
                    stringToUTF8(msg, mPtr, mLen);
                    _HttpProvider_OnReadComplete(id, 0, 0, 0, mPtr);
                    _free(mPtr);
          return;

            
                }

                wx.request({
                    url: url,
                    method: 'GET',
                    responseType: 'arraybuffer',
                    timeout: timeoutMs,
                    success: function(res) {
            if (res.statusCode >= 200 && res.statusCode < 300) {
              var data = res.data;
              var u8;
              if (data instanceof ArrayBuffer) {
                                u8 = new Uint8Array(data);

                        
                            } else if (data && data.byteLength) {
                                u8 = new Uint8Array(data);

                        
                            } else {
                                u8 = new Uint8Array(0);

                        
                            }
                            console.log("[HttpProvider] wx.request SUCCESS: id=" + id + ", size=" + u8.length);
              var ptr = _malloc(u8.length);
                            HEAPU8.set(u8, ptr);
                            _HttpProvider_OnReadComplete(id, 1, ptr, u8.length, "");
                            _free(ptr);

                    
                        }else {
              var msg = "HTTP status " + res.statusCode;
                            console.log("[HttpProvider] wx.request HTTP ERROR: " + msg);
              var mLen = lengthBytesUTF8(msg) + 1;
              var mPtr = _malloc(mLen);
                            stringToUTF8(msg, mPtr, mLen);
                            _HttpProvider_OnReadComplete(id, 0, 0, 0, mPtr);
                            _free(mPtr);

                    
                        }
                    },
                    fail: function(err) {
            var msg = err.errMsg || "wx.request failed";
                        console.log("[HttpProvider] wx.request FAIL: " + msg);
            var mLen = lengthBytesUTF8(msg) + 1;
            var mPtr = _malloc(mLen);
                        stringToUTF8(msg, mPtr, mLen);
                        _HttpProvider_OnReadComplete(id, 0, 0, 0, mPtr);
                        _free(mPtr);

                
                    }
                });

        
            },
            id, url.c_str(), configCopy.timeoutMs);
    }

#elif defined(__EMSCRIPTEN__)

    void HttpProvider::readEmscripten(uint64_t id, const std::string &url, FsResultCallback cb) {
        std::cout << "[HttpProvider] readEmscripten: id=" << id << ", url=" << url << std::endl; {
            std::lock_guard<std::mutex> lock(g_pendingHttpMutex);
            g_pendingHttpReads[id] = {id, cb};
        }

        HttpConfig configCopy; {
            std::lock_guard<std::mutex> lock(m_mutex);
            configCopy = m_config;
        }

        EM_ASM(
            {
        var id = $0;
        var url = UTF8ToString($1);
        var timeoutMs = $2;

                console.log("[HttpProvider] fetch: id=" + id + ", url=" + url);

        var controller = new AbortController();
        var timeoutId = setTimeout(function() {controller.abort(); }, timeoutMs);

                fetch(url, {method: 'GET', signal: controller.signal})
                .then(function(response) {
                    clearTimeout(timeoutId);
              if (!response.ok) {
                var msg = "HTTP status " + response.status;
                        console.log("[HttpProvider] fetch HTTP ERROR: " + msg);
                var mLen = lengthBytesUTF8(msg) + 1;
                var mPtr = _malloc(mLen);
                        stringToUTF8(msg, mPtr, mLen);
                        _HttpProvider_OnReadComplete(id, 0, 0, 0, mPtr);
                        _free(mPtr);
                return null;
              
                    }
              return response.arrayBuffer();
            
                })
                .then(function(buffer) {
              if (buffer === null)
                return;
              var u8 = new Uint8Array(buffer);
                    console.log("[HttpProvider] fetch SUCCESS: id=" + id + ", size=" + u8.length);
              var ptr = _malloc(u8.length);
                    HEAPU8.set(u8, ptr);
                    _HttpProvider_OnReadComplete(id, 1, ptr, u8.length, "");
                    _free(ptr);
            
                })
                .catch(function(err) {
                    clearTimeout(timeoutId);
              var msg = err.message || "fetch failed";
                    console.log("[HttpProvider] fetch FAIL: " + msg);
              var mLen = lengthBytesUTF8(msg) + 1;
              var mPtr = _malloc(mLen);
                    stringToUTF8(msg, mPtr, mLen);
                    _HttpProvider_OnReadComplete(id, 0, 0, 0, mPtr);
                    _free(mPtr);
            
                });
      
            },
            id, url.c_str(), configCopy.timeoutMs);
    }

#else

    void HttpProvider::readNative(uint64_t id, const std::string &url, FsResultCallback cb) {
        HttpConfig configCopy; {
            std::lock_guard<std::mutex> lock(m_mutex);
            configCopy = m_config;
        }

        std::thread([id, url, configCopy, cb, this]() {
            FsResult result;
            result.id = id; {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (m_cancelled.count(id) > 0) {
                    m_cancelled.erase(id);
                    return;
                }
            }

            std::string cmd = "curl -s -f ";
            cmd += "--connect-timeout " + std::to_string(configCopy.timeoutMs / 1000) + " ";
            cmd += "--max-time " + std::to_string(configCopy.timeoutMs / 1000) + " ";

            for (const auto &header: configCopy.headers) {
                cmd += "-H \"" + header.first + ": " + header.second + "\" ";
            }

            std::string tempFile = "/tmp/spt3d_http_" + std::to_string(id) + ".tmp";
            cmd += "-o " + tempFile + " \"" + url + "\"";

            int ret = system(cmd.c_str());

            if (ret != 0) {
                result.success = false;
                result.error = "HTTP request failed: " + url;
                if (cb)
                    cb(std::move(result));
                return;
            }

            std::ifstream file(tempFile, std::ios::binary | std::ios::ate);
            if (!file.is_open()) {
                result.success = false;
                result.error = "Failed to read downloaded file";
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
                result.error = "Failed to read downloaded data";
            }

            file.close();
            std::remove(tempFile.c_str());

            if (cb)
                cb(std::move(result));
        }).detach();
    }

#endif
} // namespace spt3d
