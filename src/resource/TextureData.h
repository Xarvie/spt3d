#pragma once

#include "../Handle.h"
#include "../Types.h"
#include <cstdint>
#include <vector>

namespace spt3d {
    struct TextureData {
        std::vector<uint8_t> pixels;
        int width = 0;
        int height = 0;
        int channels = 4;
        Fmt format = Fmt::RGBA8;

        bool valid() const { return !pixels.empty() && width > 0 && height > 0; }

        size_t byteSize() const { return pixels.size(); }

        const uint8_t *data() const { return pixels.data(); }

        static bool deserialize(const uint8_t *data, size_t size, TextureData &out);
    };
} // namespace spt3d
