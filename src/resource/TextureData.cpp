#include "TextureData.h"
#include "../../libs/stb/stb_image.h"

namespace spt3d {
    bool TextureData::deserialize(const uint8_t *data, size_t size, TextureData &out) {
        if (!data || size == 0)
            return false;

        int width, height, channels;
        stbi_set_flip_vertically_on_load(0);
        uint8_t *pixels =
                stbi_load_from_memory(data, static_cast<int>(size), &width, &height, &channels, 4);
        if (!pixels)
            return false;

        out.width = width;
        out.height = height;
        out.channels = 4;
        out.format = Fmt::RGBA8;
        out.pixels.assign(pixels, pixels + static_cast<size_t>(width) * height * 4);
        stbi_image_free(pixels);

        return true;
    }
} // namespace spt3d
