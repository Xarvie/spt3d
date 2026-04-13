#include "RenderEnums.h"

namespace spt3d {
    int FmtBytesPerPixel(Fmt f) {
        switch (f) {
            case Fmt::R8: return 1;
            case Fmt::RG8: return 2;
            case Fmt::RGB8: return 3;
            case Fmt::RGBA8: return 4;
            case Fmt::SRGB8: return 3;
            case Fmt::SRGB8A8: return 4;
            case Fmt::R16F: return 2;
            case Fmt::RG16F: return 4;
            case Fmt::RGBA16F: return 8;
            case Fmt::R32F: return 4;
            case Fmt::RG32F: return 8;
            case Fmt::RGBA32F: return 16;
            case Fmt::R11G11B10F: return 4;
            case Fmt::Depth16: return 2;
            case Fmt::Depth24: return 3;
            case Fmt::D24S8: return 4;
            case Fmt::D32F: return 4;
            case Fmt::ETC2_RGB: return 0;
            case Fmt::ETC2_RGBA: return 0;
            case Fmt::ASTC_4x4: return 0;
            case Fmt::ASTC_8x8: return 0;
            default: return 0;
        }
    }

    bool FmtIsDepth(Fmt f) {
        switch (f) {
            case Fmt::Depth16:
            case Fmt::Depth24:
            case Fmt::D24S8:
            case Fmt::D32F:
                return true;
            default:
                return false;
        }
    }

    bool FmtIsCompressed(Fmt f) {
        switch (f) {
            case Fmt::ETC2_RGB:
            case Fmt::ETC2_RGBA:
            case Fmt::ASTC_4x4:
            case Fmt::ASTC_8x8:
                return true;
            default:
                return false;
        }
    }

    bool FmtIsFloat(Fmt f) {
        switch (f) {
            case Fmt::R16F:
            case Fmt::RG16F:
            case Fmt::RGBA16F:
            case Fmt::R32F:
            case Fmt::RG32F:
            case Fmt::RGBA32F:
            case Fmt::R11G11B10F:
            case Fmt::D32F:
                return true;
            default:
                return false;
        }
    }
}
