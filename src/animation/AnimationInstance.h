#pragma once

#include "Handle.h"
#include "Types.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace spt3d {
    struct AnimationData;
    struct SkeletonData;

    class AnimationInstance {
    public:
        AnimationInstance();

        ~AnimationInstance();

        AnimationInstance(const AnimationInstance &) = delete;

        AnimationInstance &operator=(const AnimationInstance &) = delete;

        AnimationInstance(AnimationInstance &&) noexcept;

        AnimationInstance &operator=(AnimationInstance &&) noexcept;

        void setSkeleton(const SkeletonData *skeleton);

        const SkeletonData *skeleton() const;

        SkeletonHandle skeletonHandle() const;

        void play(const AnimationData *anim, float blendDuration = 0.2f);

        void crossFade(const AnimationData *anim, float duration);

        void stop();

        void pause();

        void resume();

        void setTime(float time);

        void setSpeed(float speed);

        void setLoop(bool loop);

        float time() const;

        float duration() const;

        float speed() const;

        bool isPlaying() const;

        bool isPaused() const;

        bool isLooping() const;

        const AnimationData *currentAnimation() const;

        const AnimationData *previousAnimation() const;

        float blendWeight() const;

        float blendProgress() const;

        void update(float dt);

        const std::vector<Mat4> &skinningMatrices() const;

        const Mat4 *skinningMatricesData() const;

        uint32_t skinningMatrixCount() const;

        Mat4 getJointWorldMatrix(int jointIndex) const;

        int findJointByPath(const std::string &path) const;

        bool valid() const;

        int jointCount() const;

        const Mat4* getBoneMatricesSafe(uint32_t& outCount) const;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };
} // namespace spt3d
