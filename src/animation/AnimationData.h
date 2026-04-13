#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "Handle.h"
#include "Types.h"

#include <ozz/animation/runtime/animation.h>
#include <ozz/base/containers/string.h>
#include <ozz/base/memory/unique_ptr.h>

namespace spt3d {
    struct AnimationData {
        ozz::string name;
        float duration = 0.0f;
        ozz::unique_ptr<ozz::animation::Animation> animation;

        SkeletonHandle targetSkeleton = kNullSkeleton;
        AnimationHandle handle = kNullAnimation;

        int rootMotionJoint = -1;
        bool hasRootMotion = false;

        float getDuration() const { return animation ? animation->duration() : 0.0f; }

        const char *getName() const { return name.empty() ? nullptr : name.c_str(); }

        std::string nameStr() const { return name.empty() ? "" : std::string(name.c_str()); }

        bool valid() const { return animation != nullptr; }

        void serialize(std::vector<uint8_t> &out) const;

        static bool deserialize(const uint8_t *data, size_t size, AnimationData &out);

        static constexpr uint32_t kMagic = 0x4D494E41;
        static constexpr uint32_t kVersion = 1;
    };
} // namespace spt3d
