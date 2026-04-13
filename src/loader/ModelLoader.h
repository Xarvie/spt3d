#pragma once

#include "../animation/AnimationData.h"
#include "../animation/SkeletonData.h"
#include "../resource/MeshData.h"
#include "../resource/ResRef.h"

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace spt3d {
    class ResourceSystem;

    struct ModelRequest {
        std::string meshPath;
        std::string skeletonPath;
        std::vector<std::string> animationPaths;

        std::string name;
        float timeoutSeconds = 30.0f;
    };

    struct ModelResult {
        bool success = false;
        std::string error;
        std::string failedPath;

        ResRef<MeshData> mesh;
        ResRef<SkeletonData> skeleton;
        std::vector<ResRef<AnimationData> > animations;

        int totalResources = 0;
        int loadedResources = 0;
        int failedResources = 0;

        ModelResult() = default;

        ModelResult(ModelResult &&) = default;

        ModelResult &operator=(ModelResult &&) = default;
    };

    using ModelLoadCallback = std::function<void(ModelResult)>;
    using ModelProgressCallback = std::function<void(float progress, int loaded, int total)>;

    class ModelHandle {
    public:
        ModelHandle() = default;

        explicit ModelHandle(uint64_t id) : m_id(id) {
        }

        uint64_t id() const { return m_id; }

        bool valid() const { return m_id != 0; }

        bool operator==(const ModelHandle &other) const { return m_id == other.m_id; }

        bool operator!=(const ModelHandle &other) const { return m_id != other.m_id; }

        static ModelHandle Invalid() { return ModelHandle(0); }

    private:
        uint64_t m_id = 0;
    };

    class ModelLoader {
    public:
        explicit ModelLoader(ResourceSystem &resSys);

        ~ModelLoader();

        ModelLoader(const ModelLoader &) = delete;

        ModelLoader &operator=(const ModelLoader &) = delete;

        ModelHandle load(const ModelRequest &request, ModelLoadCallback callback,
                         ModelProgressCallback progressCallback = {});

        void cancel(ModelHandle handle);

        void cancelAll();

        void update(float deltaTime);

        size_t pendingCount() const;

        bool isPending(ModelHandle handle) const;

    private:
        struct LoadState {
            std::atomic<int> completedResources{0};
            std::atomic<int> failedResources{0};
            std::atomic<bool> meshDone{false};
            std::atomic<bool> skelDone{false};
            std::vector<bool> animDone;

            std::mutex errorMtx;
            std::string firstError;
            std::string firstErrorPath;

            void recordError(const std::string &err, const std::string &path) {
                std::lock_guard<std::mutex> lk(errorMtx);
                if (firstError.empty()) {
                    firstError = err;
                    firstErrorPath = path;
                }
            }

            bool isAnimDone(size_t idx) const { return idx < animDone.size() && animDone[idx]; }

            void setAnimDone(size_t idx) {
                if (idx < animDone.size()) {
                    animDone[idx] = true;
                }
            }
        };

        struct LoadTaskInternal {
            uint64_t id = 0;
            ModelRequest request;
            ModelLoadCallback callback;
            ModelProgressCallback progressCb;

            std::shared_ptr<LoadState> state;

            ModelResult result;

            float elapsed = 0.0f;
            bool completed = false;
            bool cancelled = false;
            int totalResources = 0;
        };

        ResourceSystem &m_resSys;
        uint64_t m_nextId = 1;
        std::vector<std::unique_ptr<LoadTaskInternal> > m_tasks;
        mutable std::mutex m_mutex;
    };
} // namespace spt3d
