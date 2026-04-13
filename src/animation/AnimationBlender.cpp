#include "AnimationBlender.h"
#include "AnimationData.h"
#include "SkeletonData.h"

#include <ozz/animation/runtime/blending_job.h>
#include <ozz/animation/runtime/local_to_model_job.h>
#include <ozz/animation/runtime/sampling_job.h>
#include <ozz/base/containers/vector.h>
#include <ozz/base/maths/simd_math.h>
#include <ozz/base/maths/soa_transform.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace spt3d {
    struct AnimationBlender::Impl {
        // [fix] One SamplingJob::Context per layer. ozz's Context caches
        // keyframe indices specific to one animation — sharing a single
        // context across layers playing different animations causes
        // incorrect interpolation (joint jitter, frame skipping).
        std::vector<std::unique_ptr<ozz::animation::SamplingJob::Context>> caches;
        ozz::vector<ozz::math::SoaTransform> locals;
        ozz::vector<ozz::math::SoaTransform> blendedLocals;
        ozz::vector<ozz::math::Float4x4> models;
        std::vector<ozz::vector<ozz::math::SoaTransform> > layerLocals;
        std::vector<ozz::animation::BlendingJob::Layer> blendLayers;
    };

    AnimationBlender::AnimationBlender() : m_impl(std::make_unique<Impl>()) {
    }

    AnimationBlender::~AnimationBlender() = default;

    AnimationBlender::AnimationBlender(AnimationBlender &&other) noexcept
        : m_impl(std::move(other.m_impl)), m_skeleton(other.m_skeleton),
          m_layers(std::move(other.m_layers)), m_jointCount(other.m_jointCount),
          m_skinningMatrices(std::move(other.m_skinningMatrices)) {
        other.m_skeleton = nullptr;
        other.m_jointCount = 0;
    }

    AnimationBlender &AnimationBlender::operator=(AnimationBlender &&other) noexcept {
        if (this != &other) {
            m_impl = std::move(other.m_impl);
            m_skeleton = other.m_skeleton;
            m_layers = std::move(other.m_layers);
            m_jointCount = other.m_jointCount;
            m_skinningMatrices = std::move(other.m_skinningMatrices);
            other.m_skeleton = nullptr;
            other.m_jointCount = 0;
        }
        return *this;
    }

    SkeletonHandle AnimationBlender::skeletonHandle() const {
        return m_skeleton ? m_skeleton->handle : kNullSkeleton;
    }

    void AnimationBlender::setSkeleton(const SkeletonData *skeleton) {
        if (m_skeleton == skeleton)
            return;

        m_skeleton = skeleton;
        m_layers.clear();

        if (skeleton && skeleton->valid()) {
            allocateBuffers(skeleton->jointCount());
        } else {
            m_jointCount = 0;
            m_skinningMatrices.clear();
            m_impl->locals.clear();
            m_impl->blendedLocals.clear();
            m_impl->models.clear();
            m_impl->layerLocals.clear();
            m_impl->caches.clear();
        }
    }

    void AnimationBlender::allocateBuffers(int jointCount) {
        m_jointCount = jointCount;

        const int numSoaJoints = (jointCount + 3) / 4;

        m_impl->locals.resize(numSoaJoints);
        m_impl->blendedLocals.resize(numSoaJoints);
        m_impl->models.resize(jointCount);
        m_skinningMatrices.resize(jointCount, Mat4(1.0f));

        // Per-layer caches are created in addLayer(), not here.
        m_impl->caches.clear();
    }

    int AnimationBlender::addLayer(const AnimationLayer &layer) {
        if (!layer.animation || !layer.animation->valid()) {
            return -1;
        }

        m_layers.push_back(layer);

        const int numSoaJoints = (m_jointCount + 3) / 4;
        m_impl->layerLocals.emplace_back(numSoaJoints);
        m_impl->blendLayers.emplace_back();
        m_impl->caches.emplace_back(
            std::make_unique<ozz::animation::SamplingJob::Context>(m_jointCount));

        return static_cast<int>(m_layers.size()) - 1;
    }

    void AnimationBlender::removeLayer(int index) {
        if (index < 0 || index >= static_cast<int>(m_layers.size()))
            return;

        m_layers.erase(m_layers.begin() + index);
        m_impl->layerLocals.erase(m_impl->layerLocals.begin() + index);
        m_impl->blendLayers.erase(m_impl->blendLayers.begin() + index);
        m_impl->caches.erase(m_impl->caches.begin() + index);
    }

    void AnimationBlender::clearLayers() {
        m_layers.clear();
        m_impl->layerLocals.clear();
        m_impl->blendLayers.clear();
        m_impl->caches.clear();
    }

    void AnimationBlender::setLayerWeight(int index, float weight) {
        if (index < 0 || index >= static_cast<int>(m_layers.size()))
            return;
        m_layers[index].weight = std::clamp(weight, 0.0f, 1.0f);
    }

    void AnimationBlender::setLayerTime(int index, float time) {
        if (index < 0 || index >= static_cast<int>(m_layers.size()))
            return;
        m_layers[index].time = time;
    }

    void AnimationBlender::setLayerSpeed(int index, float speed) {
        if (index < 0 || index >= static_cast<int>(m_layers.size()))
            return;
        m_layers[index].speed = speed;
    }

    void AnimationBlender::setLayerLoop(int index, bool loop) {
        if (index < 0 || index >= static_cast<int>(m_layers.size()))
            return;
        m_layers[index].loop = loop;
    }

    void AnimationBlender::setLayerAdditive(int index, bool additive) {
        if (index < 0 || index >= static_cast<int>(m_layers.size()))
            return;
        m_layers[index].additive = additive;
    }

    void AnimationBlender::setLayerJointMask(int index, uint32_t mask) {
        if (index < 0 || index >= static_cast<int>(m_layers.size()))
            return;
        m_layers[index].jointMask = mask;
    }

    const AnimationLayer *AnimationBlender::layer(int index) const {
        if (index < 0 || index >= static_cast<int>(m_layers.size()))
            return nullptr;
        return &m_layers[index];
    }

    int AnimationBlender::layerCount() const { return static_cast<int>(m_layers.size()); }

    void AnimationBlender::update(float dt) {
        if (!m_skeleton || m_layers.empty())
            return;

        for (size_t i = 0; i < m_layers.size(); ++i) {
            AnimationLayer &l = m_layers[i];
            if (!l.animation || !l.animation->animation)
                continue;

            l.time += dt * l.speed;

            float duration = l.animation->getDuration();
            if (duration > 0.0f) {
                if (l.loop) {
                    l.time = std::fmod(l.time, duration);
                    if (l.time < 0.0f)
                        l.time += duration;
                } else {
                    l.time = std::min(l.time, duration);
                }
            }

            float ratio = duration > 0.0f ? l.time / duration : 0.0f;

            ozz::animation::SamplingJob job;
            job.animation = l.animation->animation.get();
            job.ratio = ratio;
            job.context = m_impl->caches[i].get();
            job.output = ozz::make_span(m_impl->layerLocals[i]);
            job.Run();

            m_impl->blendLayers[i].transform = ozz::make_span(m_impl->layerLocals[i]);
            m_impl->blendLayers[i].weight = l.weight;
        }

        if (m_layers.size() == 1) {
            const size_t bytes = m_impl->layerLocals[0].size() * sizeof(ozz::math::SoaTransform);
            std::memcpy(m_impl->locals.data(), m_impl->layerLocals[0].data(), bytes);
        } else {
            ozz::animation::BlendingJob blendJob;
            blendJob.layers = ozz::make_span(m_impl->blendLayers);
            blendJob.rest_pose = m_skeleton->skeleton->joint_rest_poses();
            blendJob.output = ozz::make_span(m_impl->locals);
            blendJob.Run();
        }

        ozz::animation::LocalToModelJob ltmJob;
        ltmJob.skeleton = m_skeleton->skeleton.get();
        ltmJob.input = ozz::make_span(m_impl->locals);
        ltmJob.output = ozz::make_span(m_impl->models);
        ltmJob.Run();

        computeSkinningMatrices();
    }

    void AnimationBlender::computeSkinningMatrices() {
        if (!m_skeleton || m_jointCount == 0)
            return;

        const auto &ibm = m_skeleton->inverseBindMatrices;

        for (int i = 0; i < m_jointCount; ++i) {
            const ozz::math::Float4x4 &model = m_impl->models[i];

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
                m_skinningMatrices[i] = modelMat * ibm[i];
            } else {
                m_skinningMatrices[i] = modelMat;
            }
        }
    }

    const std::vector<Mat4> &AnimationBlender::skinningMatrices() const { return m_skinningMatrices; }

    const Mat4 *AnimationBlender::skinningMatricesData() const {
        return m_skinningMatrices.empty() ? nullptr : m_skinningMatrices.data();
    }

    uint32_t AnimationBlender::skinningMatrixCount() const {
        return static_cast<uint32_t>(m_skinningMatrices.size());
    }

    bool AnimationBlender::valid() const { return m_skeleton != nullptr && m_skeleton->valid(); }

    int AnimationBlender::jointCount() const { return m_jointCount; }
} // namespace spt3d
