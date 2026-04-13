#include "InstanceManager.h"
#include "GPUDevice.h"

#include "../animation/AnimationInstance.h"

#ifdef SPT3D_WEBGL
#include <GLES3/gl3.h>
#include <GLES3/gl3ext.h>
#else
#include <glad/glad.h>
#endif

#include <algorithm>
#include <cstring>

namespace spt3d {

InstanceManager::InstanceManager() = default;

InstanceManager::~InstanceManager() {
    shutdown();
}

bool InstanceManager::init(GPUDevice* gpuDevice) {
    gpu = gpuDevice;
    if (!gpu) return false;

    if (!createGlobalInstanceVBO()) return false;
    ensureLayout();
    if (!createBoneTexture()) {
        glDeleteBuffers(1, &globalInstanceVBO_);
        globalInstanceVBO_ = 0;
        return false;
    }

    globalInstanceData_.reserve(kMaxInstances);
    return true;
}

void InstanceManager::shutdown() {
    if (boneTexture_.Valid() && gpu) {
        gpu->destroyTexture(boneTexture_);
        boneTexture_ = {};
    }
    if (globalInstanceVBO_) {
        glDeleteBuffers(1, &globalInstanceVBO_);
        globalInstanceVBO_ = 0;
    }
    layoutReady = false;
    globalVBOReady = false;
    gpu = nullptr;
}

bool InstanceManager::isValid() const {
    return globalInstanceVBO_ != 0 && boneTexture_.Valid();
}

void InstanceManager::beginFrame() {
    globalInstanceData_.clear();
}

void InstanceManager::endFrame() {
    // Data should be flushed by Renderer::endFrame before this
}

uint32_t InstanceManager::appendInstanceData(const InstanceData3D* data, uint32_t count) {
    if (!data || count == 0) return 0;

    uint32_t offset = static_cast<uint32_t>(globalInstanceData_.size());

    // Clamp to max instances
    uint32_t available = kMaxInstances - offset;
    uint32_t toAdd = (count > available) ? available : count;

    if (toAdd > 0) {
        globalInstanceData_.insert(globalInstanceData_.end(), data, data + toAdd);
    }

    return offset;
}

void InstanceManager::flushToGPU() {
    if (!globalInstanceVBO_ || globalInstanceData_.empty()) return;

    uint32_t count = static_cast<uint32_t>(globalInstanceData_.size());
    uint32_t byteSize = count * sizeof(InstanceData3D);

    glBindBuffer(GL_ARRAY_BUFFER, globalInstanceVBO_);
    // Orphan the buffer to avoid sync stalls
    glBufferData(GL_ARRAY_BUFFER, kMaxInstances * sizeof(InstanceData3D), nullptr, GL_STREAM_DRAW);
    glBufferSubData(GL_ARRAY_BUFFER, 0, byteSize, globalInstanceData_.data());
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    globalVBOReady = true;
}

bool InstanceManager::createGlobalInstanceVBO() {
    glGenBuffers(1, &globalInstanceVBO_);
    if (!globalInstanceVBO_) return false;

    glBindBuffer(GL_ARRAY_BUFFER, globalInstanceVBO_);
    glBufferData(GL_ARRAY_BUFFER,
                 kMaxInstances * sizeof(InstanceData3D),
                 nullptr, GL_STREAM_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

void InstanceManager::ensureLayout() {
    if (layoutReady) return;
    instanceLayout_ = VertexLayout::Builder()
        .add(VertexSem::InstModelCol0, VertexType::Float4, 1)
        .add(VertexSem::InstModelCol1, VertexType::Float4, 1)
        .add(VertexSem::InstModelCol2, VertexType::Float4, 1)
        .add(VertexSem::InstColor,     VertexType::Float4, 1)
        .build();
    layoutReady = true;
}

bool InstanceManager::createBoneTexture() {
    if (!gpu) return false;

    uint32_t totalFloats = kBoneTexW * kMaxInstances * 4;
    bonePixelBuf.assign(totalFloats, 0.0f);

    TexDesc desc;
    desc.width     = static_cast<int>(kBoneTexW);
    desc.height    = static_cast<int>(kMaxInstances);
    desc.format    = Fmt::RGBA32F;
    desc.genMips   = false;
    desc.minFilter = Filter::Nearest;
    desc.magFilter = Filter::Nearest;
    desc.wrapS     = Wrap::Clamp;
    desc.wrapT     = Wrap::Clamp;
    desc.pixels    = bonePixelBuf.data();

    boneTexture_ = gpu->createTexture(desc);
    return boneTexture_.Valid();
}

void InstanceManager::uploadBoneTexture(const float* pixels, uint32_t w, uint32_t h) {
    if (!gpu || !boneTexture_.Valid() || !pixels) return;
    gpu->updateTexture(boneTexture_, 0, 0, static_cast<int>(w), static_cast<int>(h), pixels);
}

InstanceManager::SkinnedPackResult InstanceManager::packSkinned(
    const Mat4* transforms,
    const AnimationInstance* const* anims,
    uint32_t count)
{
    SkinnedPackResult result{};
    if (!transforms || count == 0) return result;

    ensureLayout();
    uint32_t n = std::min(count, kMaxInstances);

    const uint32_t rowFloats = kBoneTexW * 4;

    for (uint32_t i = 0; i < n; ++i) {
        float* rowStart = bonePixelBuf.data() + i * rowFloats;

        uint32_t nBones = 0;
        const Mat4* bones = nullptr;
        if (anims[i]) {
            bones = anims[i]->getBoneMatricesSafe(nBones);
        }
        if (!bones) {
            std::fill(rowStart, rowStart + rowFloats, 0.0f);
            for (uint32_t b = 0; b < kMaxBones; ++b) {
                float* bone = rowStart + b * 4 * 4;
                bone[0] = bone[5] = bone[10] = bone[15] = 1.0f;
            }
            continue;
        }

        nBones = std::min(nBones, kMaxBones);
        for (uint32_t b = 0; b < nBones; ++b) {
            std::memcpy(rowStart + b * 16, glm::value_ptr(bones[b]), sizeof(Mat4));
        }
    }

    // Build instance data and append to global buffer
    instanceBuf.resize(n);
    for (uint32_t i = 0; i < n; ++i) {
        const Mat4& m = transforms[i];
        instanceBuf[i].setTransform(m);
        instanceBuf[i].setColor(Vec4(1.0f, 1.0f, 1.0f, 1.0f));
    }

    // Append to global instance buffer and get offset
    uint32_t offset = appendInstanceData(instanceBuf.data(), n);

    result.bonePixels   = bonePixelBuf.data();
    result.boneTexWidth  = kBoneTexW;
    result.boneTexHeight = n;
    result.instances     = globalInstanceData_.data() + offset;
    result.instanceCount = n;
    result.instanceOffset = offset;
    return result;
}

} // namespace spt3d
