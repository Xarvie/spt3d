#pragma once

#include "InstanceData.h"
#include "VertexLayout.h"

#include <cstdint>
#include <vector>

namespace spt3d {

class GPUDevice;
class AnimationInstance;

class InstanceManager {
public:
    static constexpr uint32_t kMaxInstances = 4096;
    static constexpr uint32_t kMaxBones    = 56;
    static constexpr uint32_t kBoneTexW    = kMaxBones * 4;

    struct SkinnedPackResult {
        const float*           bonePixels;
        uint32_t               boneTexWidth;
        uint32_t               boneTexHeight;
        const InstanceData3D*  instances;
        uint32_t               instanceCount;
        uint32_t               instanceOffset;  // Offset in global instance buffer
    };

    InstanceManager();
    ~InstanceManager();

    InstanceManager(const InstanceManager&) = delete;
    InstanceManager& operator=(const InstanceManager&) = delete;

    bool init(GPUDevice* gpu);
    void shutdown();
    bool isValid() const;

    // Frame lifecycle
    void beginFrame();
    void endFrame();

    // Global instance buffer allocation
    uint32_t appendInstanceData(const InstanceData3D* data, uint32_t count);
    void flushToGPU();

    // Get global instance VBO handle (as uint32_t for GPUDevice abstraction)
    uint32_t getGlobalInstanceVBO() const { return globalInstanceVBO_; }

    SkinnedPackResult packSkinned(const Mat4* transforms,
                                  const AnimationInstance* const* anims,
                                  uint32_t count);

    void uploadBoneTexture(const float* pixels, uint32_t w, uint32_t h);

    TexHandle boneTexture() const { return boneTexture_; }

    const VertexLayout& instanceLayout() const { return instanceLayout_; }

    const InstanceData3D* instanceData3D() const { return globalInstanceData_.data(); }

private:
    GPUDevice* gpu = nullptr;

    // Global instance buffer
    uint32_t globalInstanceVBO_ = 0;
    std::vector<InstanceData3D> globalInstanceData_;
    bool globalVBOReady = false;

    TexHandle boneTexture_;

    VertexLayout instanceLayout_;
    bool         layoutReady = false;

    std::vector<float>          bonePixelBuf;
    std::vector<InstanceData3D> instanceBuf;  // Temporary buffer for packSkinned

    bool createGlobalInstanceVBO();
    bool createBoneTexture();
    void ensureLayout();
};

} // namespace spt3d
