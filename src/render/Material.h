#pragma once

#include "../Handle.h"
#include "../Types.h"
#include "../RenderEnums.h"
#include "UBOLayouts.h"

#include <cstdint>
#include <cstring>

namespace spt3d {

namespace RenderQueue {
    constexpr uint8_t Background  = 10;
    constexpr uint8_t Opaque      = 50;
    constexpr uint8_t AlphaTest   = 60;
    constexpr uint8_t Transparent = 100;
    constexpr uint8_t Additive    = 110;
    constexpr uint8_t Overlay     = 200;
    constexpr uint8_t PostProcess = 240;
}

struct Material {
    ShaderHandle shader;
    RenderState  state;
    uint8_t      renderQueue = RenderQueue::Opaque;
    uint8_t      passIndex   = 0;

    TexHandle textures[8] = {};

    MaterialData data{};

    uint64_t sortKey(float depth = 0.0f, uint32_t submissionOrder = 0) const {
        float d = depth;
        if (d < 0.0f) d = 0.0f;
        if (d > 1.0f) d = 1.0f;

        uint16_t shaderIdx = shader.Index();
        uint16_t matHash   = materialHash();

        if (renderQueue >= RenderQueue::Overlay) {
            uint32_t orderBits = submissionOrder & 0xFFFFFFFF;
            return (static_cast<uint64_t>(passIndex)   << 56) |
                   (static_cast<uint64_t>(renderQueue) << 48) |
                   (static_cast<uint64_t>(orderBits));

        } else if (renderQueue >= RenderQueue::Transparent) {
            uint16_t depthBits = static_cast<uint16_t>((1.0f - d) * 65535.0f);

            return (static_cast<uint64_t>(passIndex)   << 56) |
                   (static_cast<uint64_t>(renderQueue) << 48) |
                   (static_cast<uint64_t>(depthBits)   << 32) |
                   (static_cast<uint64_t>(matHash));
        } else {
            uint16_t depthBits = static_cast<uint16_t>(d * 65535.0f);

            return (static_cast<uint64_t>(passIndex)   << 56) |
                   (static_cast<uint64_t>(renderQueue) << 48) |
                   (static_cast<uint64_t>(matHash)     << 16) |
                   (static_cast<uint64_t>(depthBits));
        }
    }

    uint32_t materialHash() const {
        uint32_t h = static_cast<uint32_t>(shader.Index());
        h ^= static_cast<uint32_t>(state.blend) << 2;
        h ^= static_cast<uint32_t>(state.cull) << 5;
        h ^= static_cast<uint32_t>(state.depth_func) << 8;
        h ^= (state.depth_write ? 1u : 0u) << 11;
        h ^= (state.depth_test  ? 1u : 0u) << 12;
        h ^= (state.color_write ? 1u : 0u) << 13;
        for (int i = 0; i < 8; ++i) {
            h ^= static_cast<uint32_t>(textures[i].Index()) << ((i * 3 + 14) & 31);
        }
        return h;
    }

    void setTexture(uint8_t unit, TexHandle tex) {
        if (unit < 8) textures[unit] = tex;
    }

    bool sameBinding(const Material& other) const {
        if (shader != other.shader) return false;
        if (state.blend != other.state.blend) return false;
        if (state.cull != other.state.cull) return false;
        if (state.depth_func != other.state.depth_func) return false;
        if (state.depth_write != other.state.depth_write) return false;
        if (state.depth_test != other.state.depth_test) return false;
        if (state.color_write != other.state.color_write) return false;
        for (int i = 0; i < 8; ++i) {
            if (textures[i] != other.textures[i]) return false;
        }
        return true;
    }

    static void applyOpaqueState(Material& m) {
        m.renderQueue       = RenderQueue::Opaque;
        m.state.blend       = BlendMode::Disabled;
        m.state.cull        = CullFace::Back;
        m.state.depth_test  = true;
        m.state.depth_write = true;
        m.state.depth_func  = DepthFunc::Less;
    }

    static void applyBlinnPhongDefaults(Material& m) {
        m.data.baseColor  = Vec4(1.0f);
        m.data.emissive   = Vec3(0.0f);
        m.data.alphaCutoff = 0.0f;
        m.data.shininess  = 32.0f;
        m.data.metallic   = 0.0f;
        m.data.roughness  = 0.5f;
        m.data.tiling     = Vec2(1.0f);
        m.data.offset     = Vec2(0.0f);
    }

    static Material DefaultPBR(ShaderHandle shader, TexHandle albedo = {}) {
        Material m;
        m.shader = shader;
        applyOpaqueState(m);
        applyBlinnPhongDefaults(m);
        m.textures[0] = albedo;
        return m;
    }

    static Material DefaultSkinned(ShaderHandle shader, TexHandle albedo = {},
                                    TexHandle normalMap = {}) {
        Material m;
        m.shader = shader;
        applyOpaqueState(m);
        applyBlinnPhongDefaults(m);
        m.textures[0] = albedo;
        if (normalMap.Valid()) m.textures[2] = normalMap;
        return m;
    }

    static Material DefaultSprite(ShaderHandle shader, TexHandle texture = {}) {
        Material m;
        m.shader      = shader;
        m.renderQueue = RenderQueue::Transparent;
        m.state.blend       = BlendMode::Alpha;
        m.state.cull        = CullFace::None;
        m.state.depth_test  = false;
        m.state.depth_write = false;
        m.data.baseColor = Vec4(1.0f);
        m.textures[0] = texture;
        return m;
    }

    static Material DefaultFlatColor(ShaderHandle shader) {
        Material m;
        m.shader      = shader;
        m.renderQueue = RenderQueue::Transparent;
        m.state.blend       = BlendMode::Alpha;
        m.state.cull        = CullFace::None;
        m.state.depth_test  = false;
        m.state.depth_write = false;
        m.data.baseColor = Vec4(1.0f);
        return m;
    }

    static Material DefaultInstancedMesh(ShaderHandle shader, TexHandle albedo = {},
                                          TexHandle normalMap = {}) {
        Material m;
        m.shader = shader;
        applyOpaqueState(m);
        applyBlinnPhongDefaults(m);
        m.textures[0] = albedo;
        if (normalMap.Valid()) m.textures[2] = normalMap;
        return m;
    }
};

} // namespace spt3d
