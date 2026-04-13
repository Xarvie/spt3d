#pragma once

#include <cstdint>

namespace spt3d {
    enum class BlendMode : uint8_t { Alpha, Additive, Multiply, PremulAlpha, Screen, Disabled };

    enum class CullFace : uint8_t { None, Back, Front };

    enum class DepthFunc : uint8_t { Less, LEqual, Greater, GEqual, Equal, Always, Never };

    struct RenderState {
        BlendMode blend = BlendMode::Disabled;
        CullFace cull = CullFace::Back;
        DepthFunc depth_func = DepthFunc::Less;
        bool depth_write = true;
        bool depth_test = true;
        bool color_write = true;
        float line_width = 1.0f;
    };

    enum class Fmt : uint8_t {
        Invalid = 0,
        R8,
        RG8,
        RGB8,
        RGBA8,
        SRGB8,
        SRGB8A8,
        R16F,
        RG16F,
        RGBA16F,
        R32F,
        RG32F,
        RGBA32F,
        R11G11B10F,
        Depth16,
        Depth24,
        D24S8,
        D32F,
        ETC2_RGB,
        ETC2_RGBA,
        ASTC_4x4,
        ASTC_8x8,
    };

    enum class Filter : uint8_t { Nearest, Linear, MipNearest, MipLinear };

    enum class Wrap : uint8_t { Repeat, Clamp, Mirror };

    // Uniform semantic tags — tell Renderer how to auto-upload each uniform.
    // Tagged uniforms are managed automatically by the upload system.
    // Untagged (None) uniforms are user-managed via onPassBegin / manual setUniform.
    enum class UniformSemantic : uint8_t {
        None = 0,           ///< User-defined; Renderer ignores this uniform

        // Per-pass: uploaded once per RenderPass
        ViewProj,          ///< Camera view-projection matrix (Mat4)
        CameraPos,         ///< World-space camera position for specular (Vec3)
        LightVP,           ///< Light view-projection for shadow pass (Mat4)

        // Per-draw / per-instance: uploaded per DrawItem
        Model,             ///< Object-to-world transform (Mat4)
        NormalMat,         ///< Inverse-transpose of model, for correct normals (Mat3)
        SkinMatrix,        ///< Skinning joint matrices array (Mat4[])

        // Per-material: uploaded when Material changes (or per-draw if no batching)
        AlbedoMap,         ///< Diffuse/albedo texture sampler (Sampler2D → unit 0)
        NormalMap,         ///< Tangent-space normal map sampler (Sampler2D → unit 2)
        BoneTex,           ///< GPU instanced bone texture (Sampler2D → unit 1)

        // Post-process / utility
        Texture,           ///< Generic texture sampler (Sampler2D → unit 0)
        Intensity,         ///< Float intensity scalar

        // Shadow mapping (per-pass, uploaded when shadow is active)
        ShadowMap,         ///< Shadow map depth texture (Sampler2D → unit 5)
        ShadowBias,        ///< Shadow constant bias (float)
        ShadowNormalBias,  ///< Shadow normal-offset bias (float)

        // PostFX integration
        LinearOutput,      ///< 1.0 = skip gamma encode (PostFX handles it); 0.0 = encode here (float)

        Count
    };

    int FmtBytesPerPixel(Fmt f);

    bool FmtIsDepth(Fmt f);

    bool FmtIsCompressed(Fmt f);

    bool FmtIsFloat(Fmt f);
} // namespace spt3d
