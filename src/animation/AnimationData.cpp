#include "AnimationData.h"

#include <ozz/base/io/archive.h>
#include <ozz/base/io/stream.h>

#include <cstring>
#include <iostream>

namespace spt3d {
    void AnimationData::serialize(std::vector<uint8_t> &out) const {
        if (!animation)
            return;

        ozz::io::MemoryStream stream;
        ozz::io::OArchive archive(&stream);

        archive << *animation;

        const size_t animSize = stream.Size();

        const std::string animName = nameStr();
        const size_t nameSize = animName.size() + 1;

        const size_t totalSize = 20 + animSize + nameSize;
        out.resize(totalSize);

        uint8_t *ptr = out.data();

        uint32_t magic = kMagic;
        std::memcpy(ptr, &magic, 4);
        ptr += 4;

        uint32_t version = kVersion;
        std::memcpy(ptr, &version, 4);
        ptr += 4;

        float dur = duration;
        std::memcpy(ptr, &dur, 4);
        ptr += 4;

        uint32_t animDataSize = static_cast<uint32_t>(animSize);
        std::memcpy(ptr, &animDataSize, 4);
        ptr += 4;

        uint32_t nameDataSize = static_cast<uint32_t>(nameSize);
        std::memcpy(ptr, &nameDataSize, 4);
        ptr += 4;

        stream.Seek(0, ozz::io::Stream::kSet);
        stream.Read(ptr, animSize);
        ptr += animSize;

        std::memcpy(ptr, animName.c_str(), nameSize);
    }

    bool AnimationData::deserialize(const uint8_t *data, size_t size, AnimationData &out) {
        if (size < 20) {
            std::cerr << "[AnimData] deserialize failed: size=" << size << " < 20" << std::endl;
            return false;
        }

        const uint8_t *ptr = data;

        uint32_t magic;
        std::memcpy(&magic, ptr, 4);
        ptr += 4;

        std::cout << "[AnimData] header: magic=0x" << std::hex << magic
                  << ", expected=0x" << kMagic
                  << std::dec << std::endl;

        if (magic != kMagic) {
            std::cerr << "[AnimData] Bad magic: expected 0x" << std::hex << kMagic
                      << ", got 0x" << magic << std::dec << std::endl;
            return false;
        }

        uint32_t version;
        std::memcpy(&version, ptr, 4);
        ptr += 4;

        std::cout << "[AnimData] version=" << version << ", expected=" << kVersion << std::endl;
        if (version != kVersion) {
            std::cerr << "[AnimData] Bad version: expected " << kVersion
                      << ", got " << version << std::endl;
            return false;
        }

        float duration;
        std::memcpy(&duration, ptr, 4);
        ptr += 4;
        out.duration = duration;

        uint32_t animDataSize;
        std::memcpy(&animDataSize, ptr, 4);
        ptr += 4;

        uint32_t nameDataSize;
        std::memcpy(&nameDataSize, ptr, 4);
        ptr += 4;

        std::cout << "[AnimData] duration=" << duration
                  << ", animDataSize=" << animDataSize
                  << ", nameDataSize=" << nameDataSize
                  << ", totalSize=" << size << std::endl;

        if (size < 20 + animDataSize + nameDataSize) {
            std::cerr << "[AnimData] Size check failed: need " << (20 + animDataSize + nameDataSize)
                      << ", have " << size << std::endl;
            return false;
        }

        ozz::io::MemoryStream stream;
        stream.Write(ptr, animDataSize);
        stream.Seek(0, ozz::io::Stream::kSet);

        ozz::io::IArchive archive(&stream);

        if (!archive.TestTag<ozz::animation::Animation>()) {
            std::cerr << "[AnimData] OZZ archive TestTag failed - not a valid ozz animation" << std::endl;
            return false;
        }

        out.animation = ozz::make_unique<ozz::animation::Animation>();
        archive >> *out.animation;

        ptr += animDataSize;

        out.name = ozz::string(reinterpret_cast<const char *>(ptr));

        std::cout << "[AnimData] Deserialize OK: name=" << out.name
                  << ", duration=" << out.duration
                  << ", tracks=" << out.animation->num_tracks()
                  << std::endl;

        return true;
    }
} // namespace spt3d
