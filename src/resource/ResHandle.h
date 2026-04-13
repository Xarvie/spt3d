#pragma once
#include "../Types.h"
#include <cstdint>
#include <functional>

namespace spt3d {
    enum class ResType : uint8_t {
        Invalid = 0,
        Texture = 1,
        Font = 2,
        Audio = 3,
        RawData = 4,
        Atlas = 5,
        Spine = 6,
        Mesh = 7,
        Skeleton = 8,
        Animation = 9,
        Shader = 10,
        MaxTypes = 11
    };

    const char *ResTypeToString(ResType type);

    enum ResTag : uint8_t {
        ResTag_None = 0,
        ResTag_Permanent = 1,
        ResTag_Level1 = 10,
        ResTag_Level2 = 11,
        ResTag_Level3 = 12,
        ResTag_UI = 20,
        ResTag_Custom = 100
    };

    const char *ResStateToString(ResState state);

    struct ResHandle {
        uint32_t value = 0;

        ResHandle() = default;

        explicit ResHandle(uint32_t v) : value(v) {
        }

        static ResHandle Make(uint16_t idx, uint8_t gen, uint8_t tag = 0) {
            return ResHandle((static_cast<uint32_t>(tag) << 24) | (static_cast<uint32_t>(gen) << 16) |
                             (static_cast<uint32_t>(idx)));
        }

        static ResHandle Invalid() { return ResHandle(0); }

        uint16_t Index() const { return static_cast<uint16_t>(value & 0xFFFF); }

        uint8_t Generation() const { return static_cast<uint8_t>((value >> 16) & 0xFF); }

        uint8_t Tag() const { return static_cast<uint8_t>((value >> 24) & 0xFF); }

        bool Valid() const { return value != 0; }

        explicit operator bool() const { return Valid(); }

        bool operator==(ResHandle o) const { return value == o.value; }

        bool operator!=(ResHandle o) const { return value != o.value; }

        bool operator<(ResHandle o) const { return value < o.value; }
    };
} // namespace spt3d

namespace std {
    template<>
    struct hash<spt3d::ResHandle> {
        size_t operator()(spt3d::ResHandle h) const noexcept { return std::hash<uint32_t>{}(h.value); }
    };
} // namespace std
