#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "Handle.h"
#include "Types.h"

namespace spt3d {
    struct SkeletonData;
    struct AnimationData;

    struct AnimationLayer {
        const AnimationData *animation = nullptr;
        float weight = 1.0f;
        float time = 0.0f;
        float speed = 1.0f;
        bool loop = true;
        bool additive = false;
        uint32_t jointMask = 0xFFFFFFFF;

        AnimationLayer() = default;

        explicit AnimationLayer(const AnimationData *anim) : animation(anim) {
        }
    };

    class AnimationBlender {
    public:
        AnimationBlender();

        ~AnimationBlender();

        AnimationBlender(const AnimationBlender &) = delete;

        AnimationBlender &operator=(const AnimationBlender &) = delete;

        AnimationBlender(AnimationBlender &&) noexcept;

        AnimationBlender &operator=(AnimationBlender &&) noexcept;

        void setSkeleton(const SkeletonData *skeleton);

        const SkeletonData *skeleton() const { return m_skeleton; }

        SkeletonHandle skeletonHandle() const;

        int addLayer(const AnimationLayer &layer);

        void removeLayer(int index);

        void clearLayers();

        void setLayerWeight(int index, float weight);

        void setLayerTime(int index, float time);

        void setLayerSpeed(int index, float speed);

        void setLayerLoop(int index, bool loop);

        void setLayerAdditive(int index, bool additive);

        void setLayerJointMask(int index, uint32_t mask);

        const AnimationLayer *layer(int index) const;

        int layerCount() const;

        void update(float dt);

        const std::vector<Mat4> &skinningMatrices() const;

        const Mat4 *skinningMatricesData() const;

        uint32_t skinningMatrixCount() const;

        bool valid() const;

        int jointCount() const;

    private:
        void allocateBuffers(int jointCount);

        void computeSkinningMatrices();

        struct Impl;
        std::unique_ptr<Impl> m_impl;
        const SkeletonData *m_skeleton = nullptr;
        std::vector<AnimationLayer> m_layers;
        int m_jointCount = 0;
        std::vector<Mat4> m_skinningMatrices;
    };
} // namespace spt3d
