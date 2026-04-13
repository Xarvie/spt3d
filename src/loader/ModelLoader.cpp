#include "ModelLoader.h"
#include "../resource/ResourceSystem.h"
#include <algorithm>
#include <iostream>

namespace spt3d {
    ModelLoader::ModelLoader(ResourceSystem &resSys) : m_resSys(resSys) {
    }

    ModelLoader::~ModelLoader() { cancelAll(); }

    ModelHandle ModelLoader::load(const ModelRequest &request, ModelLoadCallback callback,
                                  ModelProgressCallback progressCallback) {
        auto task = std::make_unique<LoadTaskInternal>();
        task->id = m_nextId++;
        task->request = request;
        task->callback = std::move(callback);
        task->progressCb = std::move(progressCallback);
        task->state = std::make_shared<LoadState>();

        task->totalResources = 0;
        if (!request.meshPath.empty())
            task->totalResources++;
        if (!request.skeletonPath.empty())
            task->totalResources++;
        task->totalResources += static_cast<int>(request.animationPaths.size());

        task->result.totalResources = task->totalResources;

        auto state = task->state;

        if (!request.meshPath.empty()) {
            task->result.mesh = m_resSys.acquire<MeshData>(
                request.meshPath, [state, path = request.meshPath](const LoadResult<MeshData> &res) {
                    state->meshDone = true;
                    state->completedResources++;
                    if (!res.success) {
                        state->failedResources++;
                        state->recordError(res.error, path);
                    }
                });
        } else {
            state->meshDone = true;
        }

        if (!request.skeletonPath.empty()) {
            task->result.skeleton = m_resSys.acquire<SkeletonData>(
                request.skeletonPath,
                [state, path = request.skeletonPath](const LoadResult<SkeletonData> &res) {
                    state->skelDone = true;
                    state->completedResources++;
                    if (!res.success) {
                        state->failedResources++;
                        state->recordError(res.error, path);
                    }
                });
        } else {
            state->skelDone = true;
        }

        state->animDone.resize(request.animationPaths.size(), false);

        task->result.animations.resize(request.animationPaths.size());
        for (size_t i = 0; i < request.animationPaths.size(); ++i) {
            task->result.animations[i] = m_resSys.acquire<AnimationData>(
                request.animationPaths[i],
                [state, path = request.animationPaths[i], i](const LoadResult<AnimationData> &res) {
                    state->setAnimDone(i);
                    state->completedResources++;
                    if (!res.success) {
                        state->failedResources++;
                        state->recordError(res.error, path);
                    }
                });
        }

        ModelHandle handle(task->id); {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_tasks.push_back(std::move(task));
        }

        return handle;
    }

    void ModelLoader::cancel(ModelHandle handle) {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = std::find_if(
            m_tasks.begin(), m_tasks.end(),
            [handle](const std::unique_ptr<LoadTaskInternal> &t) { return t->id == handle.id(); });
        if (it != m_tasks.end()) {
            (*it)->cancelled = true;
        }
    }

    void ModelLoader::cancelAll() {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (auto &task: m_tasks) {
            task->cancelled = true;
        }
        m_tasks.clear();
    }

    void ModelLoader::update(float deltaTime) {
        std::vector<std::unique_ptr<LoadTaskInternal> > completedTasks; {
            std::lock_guard<std::mutex> lock(m_mutex);
            auto it = m_tasks.begin();
            while (it != m_tasks.end()) {
                auto &task = *it;

                if (task->cancelled) {
                    it = m_tasks.erase(it);
                    continue;
                }

                task->elapsed += deltaTime;
                if (task->elapsed >= task->request.timeoutSeconds) {
                    task->state->recordError("Load timeout", "");
                }

                bool allDone = task->state->meshDone.load() && task->state->skelDone.load();
                for (size_t i = 0; i < task->state->animDone.size(); ++i) {
                    allDone = allDone && task->state->isAnimDone(i);
                }

                if (allDone || task->elapsed >= task->request.timeoutSeconds) {
                    task->result.loadedResources = task->state->completedResources.load();
                    task->result.failedResources = task->state->failedResources.load();
                    task->result.success = (task->state->failedResources.load() == 0);

                    if (!task->result.success) {
                        task->result.error = task->state->firstError;
                        task->result.failedPath = task->state->firstErrorPath;
                    }

                    completedTasks.push_back(std::move(task));
                    it = m_tasks.erase(it);
                } else {
                    if (task->progressCb) {
                        float progress = static_cast<float>(task->state->completedResources.load()) /
                                         static_cast<float>(task->totalResources);
                        task->progressCb(progress, task->state->completedResources.load(), task->totalResources);
                    }
                    ++it;
                }
            }
        }

        for (auto &task: completedTasks) {
            if (task->callback) {
                task->callback(std::move(task->result));
            }
        }
    }

    size_t ModelLoader::pendingCount() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_tasks.size();
    }

    bool ModelLoader::isPending(ModelHandle handle) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return std::any_of(
            m_tasks.begin(), m_tasks.end(),
            [handle](const std::unique_ptr<LoadTaskInternal> &t) { return t->id == handle.id(); });
    }
} // namespace spt3d
