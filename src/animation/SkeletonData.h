#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "Handle.h"
#include "Types.h"

#include <ozz/animation/runtime/skeleton.h>
#include <ozz/base/memory/unique_ptr.h>

namespace spt3d {
    struct SkeletonData {
        ozz::unique_ptr<ozz::animation::Skeleton> skeleton;

        std::vector<std::string> jointNames;
        std::vector<int> parentIndices;
        std::vector<Mat4> inverseBindMatrices;

        SkeletonHandle handle = kNullSkeleton;

        int jointCount() const { return skeleton ? skeleton->num_joints() : 0; }

        int findJoint(std::string_view name) const {
            for (int i = 0; i < static_cast<int>(jointNames.size()); ++i) {
                if (jointNames[i] == name)
                    return i;
            }
            return -1;
        }

        const char *jointName(int index) const {
            if (index < 0 || index >= static_cast<int>(jointNames.size()))
                return nullptr;
            return jointNames[index].c_str();
        }

        int parentIndex(int index) const {
            if (index < 0 || index >= static_cast<int>(parentIndices.size()))
                return -1;
            return parentIndices[index];
        }

        bool valid() const { return skeleton != nullptr; }

        void serialize(std::vector<uint8_t> &out) const;

        static bool deserialize(const uint8_t *data, size_t size, SkeletonData &out);

        static constexpr uint32_t kMagic = 0x4C454B53;
        static constexpr uint32_t kVersion = 1;
    };
} // namespace spt3d
