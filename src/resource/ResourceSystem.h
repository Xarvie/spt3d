#pragma once

#include "AsyncLoader.h"
#include "LoadResult.h"
#include "ResHandle.h"
#include "ResRef.h"
#include "ResourceRegistry.h"
#include "../Handle.h"

#include <functional>
#include <memory>
#include <string>

namespace spt3d {
    class GPUDevice;
    struct MeshData;
    struct SkeletonData;
    struct AnimationData;
    struct TextureData;
    struct ShaderDesc;
    struct TexDesc;

    class ResourceSystem {
    public:
        ResourceSystem();

        ~ResourceSystem();

        ResourceSystem(const ResourceSystem &) = delete;

        ResourceSystem &operator=(const ResourceSystem &) = delete;

        void init();

        void update();

        void shutdown();

        void setGpuDevice(GPUDevice *gpu) { m_gpu = gpu; }

        template<typename T>
        ResRef<T> acquire(const std::string &path,
                          std::function<void(const LoadResult<T> &)> callback = {});

        template<typename T>
        ResRef<T> inject(const std::string &logicName, std::shared_ptr<T> data);

        template<typename T>
        T *get(ResHandle h) const;

        template<typename T>
        std::shared_ptr<T> getShared(ResHandle h) const;

        bool isValid(ResHandle h) const;

        bool isReady(ResHandle h) const;

        ResState getState(ResHandle h) const;

        std::string getError(ResHandle h) const;

        void addRef(ResHandle h);

        void release(ResHandle h);

        void setTag(ResHandle h, uint8_t tag);

        size_t unloadByTag(uint8_t tag);

        MeshHandle gpuMesh(ResHandle h);

        TexHandle gpuTexture(ResHandle h);

        ShaderHandle gpuShader(ResHandle h);

        size_t resourceCount() const;

        size_t memoryUsage() const;

        void printDebugInfo() const;

        ResourceRegistry &registry() { return m_registry; }

        const ResourceRegistry &registry() const { return m_registry; }

    private:
        ResourceRegistry m_registry;
        AsyncLoader m_asyncLoader;
        GPUDevice *m_gpu = nullptr;

        int m_gcFrameCounter = 0;
        static constexpr int kGcInterval = 60;

        template<typename T>
        static ResType typeOf();
    };

    template<>
    inline ResType ResourceSystem::typeOf<MeshData>() { return ResType::Mesh; }

    template<>
    inline ResType ResourceSystem::typeOf<SkeletonData>() { return ResType::Skeleton; }

    template<>
    inline ResType ResourceSystem::typeOf<AnimationData>() { return ResType::Animation; }

    template<>
    inline ResType ResourceSystem::typeOf<TextureData>() { return ResType::Texture; }

    template<typename T>
    ResRef<T> ResourceSystem::acquire(const std::string &path,
                                      std::function<void(const LoadResult<T> &)> callback) {
        ResType type = typeOf<T>();

        LoadTask::GenericCallback wrappedCb;
        if (callback) {
            wrappedCb = [this, callback](ResHandle h, bool success, const std::string &error) {
                LoadResult<T> result;
                if (success) {
                    result.success = true;
                    result.data = m_registry.getCpuData<T>(h);
                } else {
                    result.success = false;
                    result.error = error;
                }
                callback(result);
            };
        }

        ResHandle h = m_asyncLoader.requestLoad(type, path, std::move(wrappedCb));
        return ResRef<T>(h, path, this);
    }

    template<typename T>
    ResRef<T> ResourceSystem::inject(const std::string &logicName, std::shared_ptr<T> data) {
        ResType type = typeOf<T>();
        ResHandle h = m_registry.allocate(type, logicName);
        m_registry.setCpuData<T>(h, std::move(data));
        m_registry.setState(h, ResState::Ready);
        return ResRef<T>(h, logicName, this);
    }

    template<typename T>
    T *ResourceSystem::get(ResHandle h) const {
        return m_registry.getCpuDataRaw<T>(h);
    }

    template<typename T>
    std::shared_ptr<T> ResourceSystem::getShared(ResHandle h) const {
        return m_registry.getCpuData<T>(h);
    }
} // namespace spt3d
