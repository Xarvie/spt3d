#ifdef __WXGAME__

#include "../../core/CallbackManager.h"
#include "../../vfs/VirtualFileSystem.h"
#include "../../vfs/providers/WxFileSystem.h"
#include "../Platform.h"
#include "WxApi.h"
#include <GLES3/gl3.h>
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
#include <iostream>
#include <map>

namespace spt3d {
    namespace detail {
        static class WxInputSystem *g_inputSystem = nullptr;
        static class WxNetworkSystem *g_networkSystem = nullptr;
        static class WxWindowSystem *g_windowSystem = nullptr;
        static class WxPlatformHub *g_platformHub = nullptr;
        static CallbackManager<HttpResponse> *g_httpCallbackManager = nullptr;

        class WxWindowSystem : public IWindowSystem {
        public:
            Signal<int, int> m_onWindowResize;
            Signal<float> m_onSafeAreaChanged;

            bool initialize() override {
                std::cout << "[WxWindow] Initialized" << std::endl;
                return true;
            }

            void shutdown() override {
            }

            void setKeepScreenOn(bool keep) override {
                EM_ASM(
                    {
                    if (typeof wx !== 'undefined')
                    wx.setKeepScreenOn({keepScreenOn : $0});
                    },
                    keep);
            }

            void setScreenBrightness(float v) override {
                EM_ASM(
                    {
                    if (typeof wx !== 'undefined')
                    wx.setScreenBrightness({value : Math.max(0, Math.min(1, $0))});
                    },
                    v);
            }

            void setMouseLock(bool) override {}

            void *getGlContext() override { return nullptr; }

            void swapBuffers() override {
            }

            WindowInfo getWindowInfo() const override {
                WindowInfo info;
                EM_ASM(
                    {
                    if (typeof wx !== 'undefined') {
                    try {
                    var si = wx.getSystemInfoSync();
                    var pr = si.pixelRatio || 1.0;
                    setValue($0, Math.floor((si.windowWidth || 0) * pr), 'i32');
                    setValue($1, Math.floor((si.windowHeight || 0) * pr), 'i32');
                    setValue($2, pr, 'float');
                    } catch (e) {
                    }
                    }
                    },
                    &info.windowWidth, &info.windowHeight, &info.pixelRatio);
                info.screenWidth = info.windowWidth;
                info.screenHeight = info.windowHeight;
                return info;
            }

            SystemInfo getSystemInfo() const override {
                SystemInfo info;
                info.platform = "wx";
                return info;
            }

            uint32_t onWindowResizeConnect(std::function<void(int, int)> slot) override {
                return m_onWindowResize.connectRaw(std::move(slot));
            }

            uint32_t onSafeAreaChangedConnect(std::function<void(float)> slot) override {
                return m_onSafeAreaChanged.connectRaw(std::move(slot));
            }
        };

        class WxInputSystem : public IInputSystem {
        public:
            Signal<const KeyEvent &> m_onKey;
            Signal<const MouseEvent &> m_onMouse;
            Signal<const TouchEvent &> m_onTouch;

            bool initialize() override {
                g_inputSystem = this;
                std::cout << "[WxInput] Initialized" << std::endl;
                return true;
            }

            void shutdown() override { g_inputSystem = nullptr; }

            void showKeyboard(const KeyboardConfig &cfg) override {
                EM_ASM(
                    {
                    if (typeof wx !== 'undefined')
                    wx.showKeyboard({
                        defaultValue : UTF8ToString($0),
                        maxLength : $1,
                        multiple : $2,
                        confirmType : UTF8ToString($3)
                        });
                    },
                    cfg.defaultValue.c_str(), cfg.maxLength, cfg.isMultiple, cfg.confirmType.c_str());
            }

            void hideKeyboard() override {
                EM_ASM({
                    if (typeof wx !== 'undefined')
                    wx.hideKeyboard();
                    });
            }

            void vibrateShort(const std::string &type) override {
                EM_ASM(
                    {
                    if (typeof wx !== 'undefined')
                    wx.vibrateShort({type : UTF8ToString($0)});
                    },
                    type.c_str());
            }

            void vibrateLong() override {
                EM_ASM({
                    if (typeof wx !== 'undefined')
                    wx.vibrateLong();
                    });
            }

            uint32_t onKeyConnect(std::function<void(const KeyEvent &)> slot) override {
                return m_onKey.connectRaw(std::move(slot));
            }

            uint32_t onMouseConnect(std::function<void(const MouseEvent &)> slot) override {
                return m_onMouse.connectRaw(std::move(slot));
            }

            uint32_t onTouchConnect(std::function<void(const TouchEvent &)> slot) override {
                return m_onTouch.connectRaw(std::move(slot));
            }
        };

        class WxNetworkSystem : public INetworkSystem {
        public:
            bool initialize() override {
                g_networkSystem = this;
                g_httpCallbackManager = &m_callbackManager;
                std::cout << "[WxNetwork] Initialized" << std::endl;
                return true;
            }

            void shutdown() override {
                g_networkSystem = nullptr;
                g_httpCallbackManager = nullptr;
            }

            void sendHttpRequest(const HttpRequest &req,
                                 std::function<void(const HttpResponse &)> cb) override {
                auto handle = m_callbackManager.add(std::move(cb), nullptr, 10.0f);
                int id = static_cast<int>(handle.getId());
                std::string headersJson = "{";
                bool first = true;
                for (const auto &h: req.headers) {
                    if (!first)
                        headersJson += ",";
                    headersJson += "\"" + h.first + "\":\"" + h.second + "\"";
                    first = false;
                }
                headersJson += "}";
                EM_ASM({
                       if (typeof wx === 'undefined')
                       return;
                       var cbId = $0;
                       var url = UTF8ToString($1);
                       var method = UTF8ToString($2) || 'GET';
                       var data = UTF8ToString($3);
                       var headers = JSON.parse(UTF8ToString($4) || '{}');
                       wx.request({
                           url: url, method: method, data: data, header: headers,
                           success: function(res) {
                           var d = typeof res.data === 'string' ? res.data : JSON.stringify(res.data);
                           var dLen = lengthBytesUTF8(d) + 1, dPtr = _malloc(dLen);
                           stringToUTF8(d, dPtr, dLen);
                           var ePtr = _malloc(1); stringToUTF8("", ePtr, 1);
                           _WxBridge_OnHttpResponse(cbId, 1, res.statusCode, dPtr, ePtr);
                           _free(dPtr); _free(ePtr);
                           },
                           fail: function(err) {
                           var msg = err.errMsg || 'request failed';
                           var mLen = lengthBytesUTF8(msg) + 1, mPtr = _malloc(mLen);
                           stringToUTF8(msg, mPtr, mLen);
                           var dPtr = _malloc(1);
                           stringToUTF8("", dPtr, 1);
                           _WxBridge_OnHttpResponse(cbId, 0, 0, dPtr, mPtr);
                           _free(dPtr);
                           _free(mPtr);
                           }
                           });
                       }, id, req.url.c_str(), req.method.c_str(), req.body.c_str(), headersJson.c_str());
            }

            std::string getNetworkType() const override {
                char buf[64] = {0};
                EM_ASM(
                    {
                    if (typeof wx !== 'undefined') {
                    try {
                    var t = wx.getNetworkType().networkType || 'unknown';
                    stringToUTF8(t, $0, 64);
                    } catch (e) {
                    }
                    }
                    },
                    buf);
                return std::string(buf);
            }

            void update(float dt) override { m_callbackManager.tick(dt); }

        private:
            CallbackManager<HttpResponse> m_callbackManager;
        };

        class WxStorageSystem : public IStorageSystem {
        public:
            bool initialize() override { return true; }

            void shutdown() override {
            }

            void setItem(const std::string &key, const std::string &value) override {
                EM_ASM(
                    {
                    if (typeof wx !== 'undefined')
                    wx.setStorageSync(UTF8ToString($0), UTF8ToString($1));
                    },
                    key.c_str(), value.c_str());
            }

            std::string getItem(const std::string &key) const override {
                char buf[4096] = {0};
                EM_ASM(
                    {
                    if (typeof wx !== 'undefined') {
                    try {
                    var v = wx.getStorageSync(UTF8ToString($0)) || "";
                    stringToUTF8(String(v), $1, 4096);
                    } catch (e) {
                    }
                    }
                    },
                    key.c_str(), buf);
                return std::string(buf);
            }

            void removeItem(const std::string &key) override {
                EM_ASM(
                    {
                    if (typeof wx !== 'undefined')
                    wx.removeStorageSync(UTF8ToString($0));
                    },
                    key.c_str());
            }

            void clearAll() override {
                EM_ASM({
                    if (typeof wx !== 'undefined')
                    wx.clearStorageSync();
                    });
            }
        };

        class WxPlatformHub : public IPlatformHub {
        public:
            Signal<> m_onAppShow;
            Signal<> m_onAppHide;
            Signal<std::string_view> m_onError;
            Signal<int> m_onMemoryWarning;

            bool initialize(const PlatformConfig &config) override {
                m_windowSystem = std::make_unique<WxWindowSystem>();
                m_inputSystem = std::make_unique<WxInputSystem>();
                m_networkSystem = std::make_unique<WxNetworkSystem>();
                m_storageSystem = std::make_unique<WxStorageSystem>();
                if (!m_windowSystem->initialize())
                    return false;
                if (!m_inputSystem->initialize())
                    return false;
                if (!m_networkSystem->initialize())
                    return false;
                if (!m_storageSystem->initialize())
                    return false;
                g_windowSystem = m_windowSystem.get();
                g_platformHub = this;

                mountFileSystems();

                if (config.targetFps > 0) {
                    wxapi::setPreferredFramesPerSecond(config.targetFps);
                }

                std::cout << "[WxPlatformHub] Initialized" << std::endl;
                return true;
            }

        private:
            void mountFileSystems() {
                auto &vfs = VirtualFileSystem::Instance();
                vfs.mount(
                    WxFileSystemProvider::SchemeForType(WxFileSystemProvider::RootType::Package),
                    std::make_unique<WxFileSystemProvider>(WxFileSystemProvider::RootType::Package));
                vfs.mount(
                    WxFileSystemProvider::SchemeForType(WxFileSystemProvider::RootType::UserData),
                    std::make_unique<WxFileSystemProvider>(WxFileSystemProvider::RootType::UserData));
                vfs.mount(
                    WxFileSystemProvider::SchemeForType(WxFileSystemProvider::RootType::Cache),
                    std::make_unique<WxFileSystemProvider>(WxFileSystemProvider::RootType::Cache));
                std::cout << "[WxPlatformHub] File systems mounted: package://, userdata://, cache://"
                        << std::endl;
            }

        public:
            void runMainLoop(std::function<void(float)> updateFunc) override {
                m_updateFunc = std::move(updateFunc);
                m_lastTime = emscripten_get_now() / 1000.0;
                emscripten_set_main_loop_arg(
                    [](void *arg) {
                        auto *self = static_cast<WxPlatformHub *>(arg);
                        double now = emscripten_get_now() / 1000.0;
                        float dt = std::min(static_cast<float>(now - self->m_lastTime), 0.1f);
                        self->m_lastTime = now;

                        self->m_networkSystem->update(dt);
                        if (self->m_updateFunc)
                            self->m_updateFunc(dt);
                        glFlush();
                        emscripten_webgl_commit_frame();
                    },
                    this, 0, 1);
            }

            void shutdown() override {
                g_platformHub = nullptr;
                emscripten_cancel_main_loop();
            }

            void exitApplication() override { shutdown(); }

            IWindowSystem *getWindowSystem() const override { return m_windowSystem.get(); }

            IInputSystem *getInputSystem() const override { return m_inputSystem.get(); }

            IAudioSystem *getAudioSystem() const override { return nullptr; }

            INetworkSystem *getNetworkSystem() const override { return m_networkSystem.get(); }

            IStorageSystem *getStorageSystem() const override { return m_storageSystem.get(); }

            uint32_t onAppShowConnect(std::function<void()> slot) override {
                return m_onAppShow.connectRaw(std::move(slot));
            }

            uint32_t onAppHideConnect(std::function<void()> slot) override {
                return m_onAppHide.connectRaw(std::move(slot));
            }

            uint32_t onErrorConnect(std::function<void(std::string_view)> slot) override {
                return m_onError.connectRaw(std::move(slot));
            }

            uint32_t onMemoryWarningConnect(std::function<void(int)> slot) override {
                return m_onMemoryWarning.connectRaw(std::move(slot));
            }

            void setTargetFps(int fps) override {
                wxapi::setPreferredFramesPerSecond(fps);
            }

        private:
            double m_lastTime = 0.0;
            std::function<void(float)> m_updateFunc;
            std::unique_ptr<WxWindowSystem> m_windowSystem;
            std::unique_ptr<WxInputSystem> m_inputSystem;
            std::unique_ptr<WxNetworkSystem> m_networkSystem;
            std::unique_ptr<IStorageSystem> m_storageSystem;
        };

        extern "C" {
        EMSCRIPTEN_KEEPALIVE void WxBridge_OnTouch(int type, int id, float x, float y, float ts) {
            if (g_inputSystem) {
                TouchEvent te;
                te.type = static_cast<TouchEvent::Type>(type);
                te.id = id;
                te.x = x;
                te.y = y;
                te.timestamp = ts;
                g_inputSystem->m_onTouch.emit(te);
            }
        }

        EMSCRIPTEN_KEEPALIVE void WxBridge_OnKey(int type, const char *key, const char *code,
                                                 float ts) {
            if (g_inputSystem) {
                KeyEvent ke;
                ke.type = static_cast<KeyEvent::Type>(type);
                ke.key = key ? key : "";
                ke.code = code ? code : "";
                ke.timestamp = ts;
                g_inputSystem->m_onKey.emit(ke);
            }
        }

        EMSCRIPTEN_KEEPALIVE void WxBridge_OnMouse(int type, float x, float y, int btn, float dx,
                                                   float dy, float ts) {
            if (g_inputSystem) {
                MouseEvent me;
                me.type = static_cast<MouseEvent::Type>(type);
                me.x = x;
                me.y = y;
                me.button = btn;
                me.deltaX = dx;
                me.deltaY = dy;
                me.timestamp = ts;
                g_inputSystem->m_onMouse.emit(me);
            }
        }

        EMSCRIPTEN_KEEPALIVE void WxBridge_OnResize(int w, int h) {
            if (g_windowSystem)
                g_windowSystem->m_onWindowResize.emit(w, h);
        }

        EMSCRIPTEN_KEEPALIVE void WxBridge_OnSafeAreaChange(int l, int t, int r, int b) {
            if (g_windowSystem)
                g_windowSystem->m_onSafeAreaChanged.emit(static_cast<float>(r - l));
        }

        EMSCRIPTEN_KEEPALIVE void WxBridge_OnHttpResponse(int cbId, int success, int status,
                                                          const char *data, const char *errMsg) {
            if (g_httpCallbackManager) {
                HttpResponse resp;
                resp.success = success != 0;
                resp.statusCode = status;
                resp.body = data ? data : "";
                resp.errMsg = errMsg ? errMsg : "";
                g_httpCallbackManager->invoke(cbId, resp);
            }
        }

        EMSCRIPTEN_KEEPALIVE void WxBridge_OnAppShow() {
            if (g_platformHub)
                g_platformHub->m_onAppShow.emit();
        }

        EMSCRIPTEN_KEEPALIVE void WxBridge_OnAppHide() {
            if (g_platformHub)
                g_platformHub->m_onAppHide.emit();
        }

        EMSCRIPTEN_KEEPALIVE void WxBridge_OnError(const char *msg) {
            if (g_platformHub)
                g_platformHub->m_onError.emit(msg ? msg : "");
        }

        EMSCRIPTEN_KEEPALIVE void WxBridge_OnMemoryWarning(int level) {
            if (g_platformHub)
                g_platformHub->m_onMemoryWarning.emit(level);
        }
        }

        std::unique_ptr<IPlatformHub> createPlatform_Wx() {
            return std::make_unique<WxPlatformHub>();
        }
    } // namespace detail
} // namespace spt3d

#endif // __WXGAME__
