#include "SkeletonData.h"

#include <ozz/base/containers/vector.h>
#include <ozz/base/io/archive.h>
#include <ozz/base/io/stream.h>
#include <ozz/base/maths/soa_transform.h>

#include <algorithm>
#include <cstring>
#include <iostream>

namespace spt3d {
    void SkeletonData::serialize(std::vector<uint8_t> &out) const {
        if (!skeleton)
            return;

        ozz::io::MemoryStream stream;
        ozz::io::OArchive archive(&stream);

        archive << *skeleton;

        const size_t skeletonSize = stream.Size();

        const size_t nameTableOffset = sizeof(uint32_t) * 4 + skeletonSize;
        size_t nameTableSize = 0;
        for (const auto &name: jointNames) {
            nameTableSize += name.size() + 1;
        }

        const size_t ibmOffset = nameTableOffset + nameTableSize;
        const size_t ibmSize = inverseBindMatrices.size() * sizeof(Mat4);

        const size_t totalSize = ibmOffset + ibmSize;
        out.resize(totalSize);

        uint8_t *ptr = out.data();

        uint32_t magic = kMagic;
        std::memcpy(ptr, &magic, 4);
        ptr += 4;

        uint32_t version = kVersion;
        std::memcpy(ptr, &version, 4);
        ptr += 4;

        uint32_t jointCount = static_cast<uint32_t>(jointNames.size());
        std::memcpy(ptr, &jointCount, 4);
        ptr += 4;

        uint32_t skeletonDataSize = static_cast<uint32_t>(skeletonSize);
        std::memcpy(ptr, &skeletonDataSize, 4);
        ptr += 4;

        stream.Seek(0, ozz::io::Stream::kSet);
        stream.Read(ptr, skeletonSize);
        ptr += skeletonSize;

        for (const auto &name: jointNames) {
            std::memcpy(ptr, name.c_str(), name.size() + 1);
            ptr += name.size() + 1;
        }

        if (!inverseBindMatrices.empty()) {
            std::memcpy(ptr, inverseBindMatrices.data(), ibmSize);
        }
    }

    bool SkeletonData::deserialize(const uint8_t *data, size_t size, SkeletonData &out) {
        if (size < 16)
            return false;

        const uint8_t *ptr = data;

        uint32_t magic;
        std::memcpy(&magic, ptr, 4);
        ptr += 4;
        if (magic != kMagic)
            return false;

        uint32_t version;
        std::memcpy(&version, ptr, 4);
        ptr += 4;
        if (version != kVersion)
            return false;

        uint32_t jointCount;
        std::memcpy(&jointCount, ptr, 4);
        ptr += 4;

        uint32_t skeletonDataSize;
        std::memcpy(&skeletonDataSize, ptr, 4);
        ptr += 4;

        if (size < 16 + skeletonDataSize)
            return false;

        ozz::io::MemoryStream stream;
        stream.Write(ptr, skeletonDataSize);
        stream.Seek(0, ozz::io::Stream::kSet);

        ozz::io::IArchive archive(&stream);

        if (!archive.TestTag<ozz::animation::Skeleton>())
            return false;

        out.skeleton = ozz::make_unique<ozz::animation::Skeleton>();
        archive >> *out.skeleton;

        ptr += skeletonDataSize;

        out.jointNames.resize(jointCount);
        for (uint32_t i = 0; i < jointCount; ++i) {
            const char *str = reinterpret_cast<const char *>(ptr);
            out.jointNames[i] = str;
            ptr += out.jointNames[i].size() + 1;
        }

        out.parentIndices.resize(jointCount);
        for (uint32_t i = 0; i < jointCount; ++i) {
            out.parentIndices[i] = out.skeleton->joint_parents()[i];
        }

        const size_t remaining = size - (ptr - data);
        const size_t expectedIBM = jointCount * sizeof(Mat4);

        if (remaining >= expectedIBM) {
            out.inverseBindMatrices.resize(jointCount);
            std::memcpy(out.inverseBindMatrices.data(), ptr, expectedIBM);
        } else {
            out.inverseBindMatrices.clear();
            out.inverseBindMatrices.resize(jointCount, Mat4(1.0f));
        }

        return true;
    }
} // namespace spt3d
