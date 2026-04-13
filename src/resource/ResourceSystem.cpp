#include "ResourceSystem.h"
#include "../animation/AnimationData.h"
#include "../animation/SkeletonData.h"
#include "../resource/MeshData.h"
#include "../resource/TextureData.h"
#include "ResRef.h"

#ifdef USE_GPU_DEVICE
#include "../gpu/GPUDevice.h"
#endif

#include <iostream>

namespace spt3d {
    ResourceSystem::ResourceSystem() : m_registry(), m_asyncLoader(m_registry) {
    }

    ResourceSystem::~ResourceSystem() { shutdown(); }

    void ResourceSystem::init() {
        m_asyncLoader.registerDeserializer(
            ResType::Mesh,
            [](const uint8_t *data, size_t size, std::string &err) -> std::shared_ptr<void> {
                auto mesh = std::make_shared<MeshData>();
                if (MeshData::deserialize(data, size, *mesh)) {
                    return mesh;
                }
                err = "MeshData deserialization failed";
                return nullptr;
            });

        m_asyncLoader.registerDeserializer(
            ResType::Skeleton,
            [](const uint8_t *data, size_t size, std::string &err) -> std::shared_ptr<void> {
                auto skel = std::make_shared<SkeletonData>();
                if (SkeletonData::deserialize(data, size, *skel)) {
                    return skel;
                }
                err = "SkeletonData deserialization failed";
                return nullptr;
            });

        m_asyncLoader.registerDeserializer(
            ResType::Animation,
            [](const uint8_t *data, size_t size, std::string &err) -> std::shared_ptr<void> {
                auto anim = std::make_shared<AnimationData>();
                if (AnimationData::deserialize(data, size, *anim)) {
                    return anim;
                }
                err = "AnimationData deserialization failed";
                return nullptr;
            });

        m_asyncLoader.registerDeserializer(
            ResType::Texture,
            [](const uint8_t *data, size_t size, std::string &err) -> std::shared_ptr<void> {
                auto tex = std::make_shared<TextureData>();
                if (TextureData::deserialize(data, size, *tex)) {
                    return tex;
                }
                err = "TextureData deserialization failed";
                return nullptr;
            });
    }

    void ResourceSystem::update() {
        m_asyncLoader.processCompleted();

        if (++m_gcFrameCounter >= kGcInterval) {
            m_gcFrameCounter = 0;

            std::vector<GpuCleanupInfo> gpuCleanup;
            size_t freed = m_registry.garbageCollect(gpuCleanup);

#ifdef USE_GPU_DEVICE
            for (const auto &info: gpuCleanup) {
                switch (info.type) {
                    case ResType::Mesh: {
                        MeshHandle mh;
                        mh.value = info.gpuHandle;
                        if (mh.Valid() && m_gpu) {
                            m_gpu->destroyMesh(mh);
                        }
                        break;
                    }
                    case ResType::Texture: {
                        TexHandle th;
                        th.value = info.gpuHandle;
                        if (th.Valid() && m_gpu) {
                            m_gpu->destroyTexture(th);
                        }
                        break;
                    }
                    case ResType::Shader: {
                        ShaderHandle sh;
                        sh.value = info.gpuHandle;
                        if (sh.Valid() && m_gpu) {
                            m_gpu->destroyShader(sh);
                        }
                        break;
                    }
                    default:
                        break;
                }
            }
#endif

            if (freed > 0) {
                std::cout << "[ResourceSystem] GC freed " << freed << " resources" << std::endl;
            }
        }
    }

    void ResourceSystem::shutdown() {
        m_asyncLoader.cancelAll();
        m_registry.clearAll();
    }

    bool ResourceSystem::isValid(ResHandle h) const { return m_registry.isValid(h); }

    bool ResourceSystem::isReady(ResHandle h) const { return m_registry.isReady(h); }

    ResState ResourceSystem::getState(ResHandle h) const { return m_registry.getState(h); }

    std::string ResourceSystem::getError(ResHandle h) const { return m_registry.getError(h); }

    void ResourceSystem::addRef(ResHandle h) { m_registry.addRef(h); }

    void ResourceSystem::release(ResHandle h) { m_registry.release(h); }

    void ResourceSystem::setTag(ResHandle h, uint8_t tag) { m_registry.setTag(h, tag); }

    size_t ResourceSystem::unloadByTag(uint8_t tag) { return m_registry.unloadByTag(tag); }

    size_t ResourceSystem::resourceCount() const { return m_registry.resourceCount(); }

    size_t ResourceSystem::memoryUsage() const { return m_registry.memoryUsage(); }

    void ResourceSystem::printDebugInfo() const { m_registry.printDebugInfo(); }

#ifdef USE_GPU_DEVICE
    MeshHandle ResourceSystem::gpuMesh(ResHandle h) {
        if (!m_gpu || !isValid(h))
            return MeshHandle{};

        uint32_t existingGpuHandle = 0;
        if (m_registry.getGpuHandleIfType(h, ResType::Mesh, existingGpuHandle)) {
            if (existingGpuHandle != 0) {
                return MeshHandle{existingGpuHandle};
            }
        } else {
            return MeshHandle{};
        }

        auto meshData = getShared<MeshData>(h);
        if (!meshData)
            return MeshHandle{};

        MeshHandle gpu = m_gpu->createMesh(*meshData);
        if (gpu.Valid()) {
            m_registry.setGpuHandleAtomic(h, gpu.value);
        }
        return gpu;
    }

    TexHandle ResourceSystem::gpuTexture(ResHandle h) {
        if (!m_gpu || !isValid(h))
            return TexHandle{};

        uint32_t existingGpuHandle = 0;
        if (m_registry.getGpuHandleIfType(h, ResType::Texture, existingGpuHandle)) {
            if (existingGpuHandle != 0) {
                return TexHandle{existingGpuHandle};
            }
        } else {
            return TexHandle{};
        }

        auto texData = getShared<TextureData>(h);
        if (!texData)
            return TexHandle{};

        TexDesc desc;
        desc.width = texData->width;
        desc.height = texData->height;
        desc.format = texData->format;
        TexHandle gpu = m_gpu->createTexture(desc, texData->data());
        if (gpu.Valid()) {
            m_registry.setGpuHandleAtomic(h, gpu.value);
        }
        return gpu;
    }

    ShaderHandle ResourceSystem::gpuShader(ResHandle h) {
        if (!m_gpu || !isValid(h))
            return ShaderHandle{};

        uint32_t existingGpuHandle = 0;
        if (m_registry.getGpuHandleIfType(h, ResType::Shader, existingGpuHandle)) {
            if (existingGpuHandle != 0) {
                return ShaderHandle{existingGpuHandle};
            }
        } else {
            return ShaderHandle{};
        }

        auto shaderData = getShared<ShaderDesc>(h);
        if (!shaderData)
            return ShaderHandle{};

        ShaderHandle gpu = m_gpu->createShader(*shaderData);
        if (gpu.Valid()) {
            m_registry.setGpuHandleAtomic(h, gpu.value);
        }
        return gpu;
    }
#else
    MeshHandle ResourceSystem::gpuMesh(ResHandle) { return MeshHandle{}; }
    TexHandle ResourceSystem::gpuTexture(ResHandle) { return TexHandle{}; }
    ShaderHandle ResourceSystem::gpuShader(ResHandle) { return ShaderHandle{}; }
#endif
} // namespace spt3d
