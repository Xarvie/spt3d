#include "AnimationInstance.h"

#include "AnimationData.h"
#include "Handle.h"
#include "SkeletonData.h"
#include "Types.h"

#include <ozz/animation/runtime/blending_job.h>
#include <ozz/animation/runtime/local_to_model_job.h>
#include <ozz/animation/runtime/sampling_job.h>
#include <ozz/base/containers/vector.h>
#include <ozz/base/maths/simd_math.h>
#include <ozz/base/maths/soa_transform.h>

#include <algorithm>
#include <cmath>
#include <iostream>

namespace spt3d {
    static constexpr uint32_t kMaxSafeBones = 56;
    static Mat4 s_bindPose[kMaxSafeBones];

    struct BindPoseInit {
        BindPoseInit() {
            for (uint32_t i = 0; i < kMaxSafeBones; ++i) s_bindPose[i] = Mat4(1.0f);
        }
    };
    static BindPoseInit s_bindPoseInit;

    struct AnimationInstance::Impl {
        const SkeletonData *skeleton = nullptr;
        const AnimationData *currentAnim = nullptr;
        const AnimationData *previousAnim = nullptr;

        float currentTime = 0.0f;
        float previousTime = 0.0f;
        float duration = 0.0f;
        float speed = 1.0f;
        float blendDuration = 0.0f;
        float blendTime = 0.0f;

        bool isPlaying = false;
        bool isPaused = false;
        bool loop = true;

        int jointCount = 0;

        ozz::vector<ozz::math::SoaTransform> locals;
        ozz::vector<ozz::math::SoaTransform> localsPrev;
        ozz::vector<ozz::math::Float4x4> models;
        std::vector<Mat4> skinningMatrices;

        std::unique_ptr<ozz::animation::SamplingJob::Context> cache;
        std::unique_ptr<ozz::animation::SamplingJob::Context> cachePrev;

        void allocateBuffers(int count);

        void computeSkinningMatrices();

        void sampleAnimation(const AnimationData *anim, float time,
                             ozz::span<ozz::math::SoaTransform> &output,
                             ozz::animation::SamplingJob::Context *ctx);
    };

    void AnimationInstance::Impl::allocateBuffers(int count) {
        jointCount = count;

        const int numSoaJoints = (count + 3) / 4;
        locals.resize(numSoaJoints);
        localsPrev.resize(numSoaJoints);
        models.resize(count);
        skinningMatrices.resize(count, Mat4(1.0f));

        cache = std::make_unique<ozz::animation::SamplingJob::Context>(count);
        cachePrev = std::make_unique<ozz::animation::SamplingJob::Context>(count);
    }

    void AnimationInstance::Impl::computeSkinningMatrices() {
        if (!skeleton || jointCount == 0)
            return;

        const auto &ibm = skeleton->inverseBindMatrices;

        for (int i = 0; i < jointCount; ++i) {
            const ozz::math::Float4x4 &model = models[i];

            Mat4 modelMat;
            for (int row = 0; row < 4; ++row) {
                const ozz::math::SimdFloat4 &r = model.cols[row];
                alignas(16) float vals[4];
                ozz::math::StorePtrU(r, vals);
                modelMat[row][0] = vals[0];
                modelMat[row][1] = vals[1];
                modelMat[row][2] = vals[2];
                modelMat[row][3] = vals[3];
            }

            if (static_cast<size_t>(i) < ibm.size()) {
                skinningMatrices[i] = modelMat * ibm[i];
            } else {
                skinningMatrices[i] = modelMat;
            }
        }
    }

    void AnimationInstance::Impl::sampleAnimation(const AnimationData *anim, float time,
                                                  ozz::span<ozz::math::SoaTransform> &output,
                                                  ozz::animation::SamplingJob::Context *ctx) {
        if (!anim || !anim->animation || !ctx)
            return;

        float ratio = 0.0f;
        if (anim->getDuration() > 0.0f) {
            ratio = time / anim->getDuration();
        }

        ozz::animation::SamplingJob job;
        job.animation = anim->animation.get();
        job.ratio = ratio;
        job.context = ctx;
        job.output = output;
        job.Run();
    }

    AnimationInstance::AnimationInstance() : impl(std::make_unique<Impl>()) {
    }

    AnimationInstance::~AnimationInstance() = default;

    AnimationInstance::AnimationInstance(AnimationInstance &&other) noexcept
        : impl(std::move(other.impl)) {
    }

    AnimationInstance &AnimationInstance::operator=(AnimationInstance &&other) noexcept {
        if (this != &other) {
            impl = std::move(other.impl);
        }
        return *this;
    }

    void AnimationInstance::setSkeleton(const SkeletonData *skeleton) {
        if (impl->skeleton == skeleton)
            return;

        impl->skeleton = skeleton;
        impl->currentAnim = nullptr;
        impl->previousAnim = nullptr;
        impl->currentTime = 0.0f;
        impl->previousTime = 0.0f;
        impl->isPlaying = false;
        impl->isPaused = false;

        if (skeleton && skeleton->valid()) {
            impl->allocateBuffers(skeleton->jointCount());
        } else {
            impl->jointCount = 0;
            impl->locals.clear();
            impl->localsPrev.clear();
            impl->models.clear();
            impl->skinningMatrices.clear();
            impl->cache.reset();
            impl->cachePrev.reset();
        }
    }

    const SkeletonData *AnimationInstance::skeleton() const { return impl->skeleton; }

    SkeletonHandle AnimationInstance::skeletonHandle() const {
        return impl->skeleton ? impl->skeleton->handle : kNullSkeleton;
    }

    void AnimationInstance::play(const AnimationData *anim, float blendDuration) {
        if (!anim || !anim->valid())
            return;

        if (impl->currentAnim && blendDuration > 0.0f && impl->isPlaying) {
            impl->previousAnim = impl->currentAnim;
            impl->previousTime = impl->currentTime;
            impl->blendDuration = blendDuration;
            impl->blendTime = 0.0f;
        } else {
            impl->previousAnim = nullptr;
            impl->previousTime = 0.0f;
            impl->blendDuration = 0.0f;
            impl->blendTime = 0.0f;
        }

        impl->currentAnim = anim;
        impl->currentTime = 0.0f;
        impl->duration = anim->getDuration();
        impl->isPlaying = true;
        impl->isPaused = false;
    }

    void AnimationInstance::crossFade(const AnimationData *anim, float duration) {
        play(anim, duration);
    }

    void AnimationInstance::stop() {
        impl->isPlaying = false;
        impl->isPaused = false;
        impl->currentTime = 0.0f;
        impl->previousAnim = nullptr;
        impl->blendDuration = 0.0f;
        impl->blendTime = 0.0f;
    }

    void AnimationInstance::pause() {
        if (impl->isPlaying) {
            impl->isPaused = true;
        }
    }

    void AnimationInstance::resume() {
        if (impl->isPlaying && impl->isPaused) {
            impl->isPaused = false;
        }
    }

    void AnimationInstance::setTime(float time) {
        impl->currentTime = std::max(0.0f, time);
        if (impl->duration > 0.0f && impl->currentTime > impl->duration) {
            if (impl->loop) {
                impl->currentTime = std::fmod(impl->currentTime, impl->duration);
            } else {
                impl->currentTime = impl->duration;
            }
        }
    }

    void AnimationInstance::setSpeed(float speed) { impl->speed = speed; }

    void AnimationInstance::setLoop(bool loop) { impl->loop = loop; }

    float AnimationInstance::time() const { return impl->currentTime; }

    float AnimationInstance::duration() const { return impl->duration; }

    float AnimationInstance::speed() const { return impl->speed; }

    bool AnimationInstance::isPlaying() const { return impl->isPlaying; }

    bool AnimationInstance::isPaused() const { return impl->isPaused; }

    bool AnimationInstance::isLooping() const { return impl->loop; }

    const AnimationData *AnimationInstance::currentAnimation() const { return impl->currentAnim; }

    const AnimationData *AnimationInstance::previousAnimation() const { return impl->previousAnim; }

    float AnimationInstance::blendWeight() const {
        if (impl->blendDuration <= 0.0f)
            return 1.0f;
        return std::min(1.0f, impl->blendTime / impl->blendDuration);
    }

    float AnimationInstance::blendProgress() const { return blendWeight(); }

    void AnimationInstance::update(float dt) {
        if (!impl->isPlaying || impl->isPaused || !impl->currentAnim || !impl->skeleton)
            return;

        impl->currentTime += dt * impl->speed;

        if (impl->loop && impl->duration > 0.0f) {
            impl->currentTime = std::fmod(impl->currentTime, impl->duration);
            if (impl->currentTime < 0.0f)
                impl->currentTime += impl->duration;
        } else if (impl->currentTime >= impl->duration) {
            impl->currentTime = impl->duration;
            impl->isPlaying = false;
        }

        if (impl->previousAnim && impl->blendTime < impl->blendDuration) {
            impl->previousTime += dt * impl->speed;
            if (impl->loop && impl->previousAnim->getDuration() > 0.0f) {
                impl->previousTime = std::fmod(impl->previousTime, impl->previousAnim->getDuration());
            }

            impl->blendTime += dt;
            if (impl->blendTime >= impl->blendDuration) {
                impl->previousAnim = nullptr;
            }
        }

        auto localsSpan = ozz::make_span(impl->locals);
        impl->sampleAnimation(impl->currentAnim, impl->currentTime, localsSpan,
                                impl->cache.get());

        if (impl->previousAnim && impl->blendTime < impl->blendDuration) {
            auto localsPrevSpan = ozz::make_span(impl->localsPrev);
            impl->sampleAnimation(impl->previousAnim, impl->previousTime, localsPrevSpan,
                                    impl->cachePrev.get());

            const float weight = blendWeight();
            ozz::animation::BlendingJob::Layer layers[2];
            layers[0].transform = ozz::make_span(impl->locals);
            layers[0].weight = weight;
            layers[1].transform = ozz::make_span(impl->localsPrev);
            layers[1].weight = 1.0f - weight;

            ozz::animation::BlendingJob blendJob;
            blendJob.layers = layers;
            blendJob.rest_pose = impl->skeleton->skeleton->joint_rest_poses();
            blendJob.output = ozz::make_span(impl->locals);

            blendJob.Run();
        }

        ozz::animation::LocalToModelJob ltmJob;
        ltmJob.skeleton = impl->skeleton->skeleton.get();
        ltmJob.input = ozz::make_span(impl->locals);
        ltmJob.output = ozz::make_span(impl->models);
        ltmJob.Run();

        impl->computeSkinningMatrices();
    }

    const std::vector<Mat4> &AnimationInstance::skinningMatrices() const {
        return impl->skinningMatrices;
    }

    const Mat4 *AnimationInstance::skinningMatricesData() const {
        return impl->skinningMatrices.empty() ? nullptr : impl->skinningMatrices.data();
    }

    uint32_t AnimationInstance::skinningMatrixCount() const {
        return static_cast<uint32_t>(impl->skinningMatrices.size());
    }

    Mat4 AnimationInstance::getJointWorldMatrix(int jointIndex) const {
        if (jointIndex < 0 || jointIndex >= impl->jointCount || impl->models.empty()) {
            return Mat4(1.0f);
        }

        const ozz::math::Float4x4 &model = impl->models[jointIndex];

        Mat4 modelMat;
        for (int row = 0; row < 4; ++row) {
            const ozz::math::SimdFloat4 &r = model.cols[row];
            alignas(16) float vals[4];
            ozz::math::StorePtrU(r, vals);
            modelMat[row][0] = vals[0];
            modelMat[row][1] = vals[1];
            modelMat[row][2] = vals[2];
            modelMat[row][3] = vals[3];
        }

        return modelMat;
    }

    int AnimationInstance::findJointByPath(const std::string &path) const {
        if (!impl->skeleton)
            return -1;

        for (int i = 0; i < impl->jointCount; ++i) {
            if (impl->skeleton->jointNames.size() > static_cast<size_t>(i)) {
                if (impl->skeleton->jointNames[i] == path) {
                    return i;
                }
            }
        }
        return -1;
    }

    bool AnimationInstance::valid() const {
        return impl->skeleton != nullptr && impl->skeleton->valid();
    }

    int AnimationInstance::jointCount() const { return impl->jointCount; }

    const Mat4* AnimationInstance::getBoneMatricesSafe(uint32_t& outCount) const {
        if (!impl->skeleton) {
            outCount = 0;
            return nullptr;
        }

        if (impl->currentAnim && impl->isPlaying) {
            outCount = static_cast<uint32_t>(impl->skinningMatrices.size());
            return impl->skinningMatrices.empty() ? nullptr : impl->skinningMatrices.data();
        }

        outCount = std::min(static_cast<uint32_t>(impl->jointCount), kMaxSafeBones);
        return s_bindPose;
    }
} // namespace spt3d
