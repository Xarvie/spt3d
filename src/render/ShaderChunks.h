#pragma once

namespace spt3d {
namespace ShaderChunks {

// Blinn-Phong: Lambert + specular highlight. Outputs linearColor.
// Requires: v_worldPos (vec3), N (vec3) already defined,
//           uniforms u_shininess (float), u_cameraPos (vec3),
//           albedo (vec4) already computed.
// Note: Outputs linearColor (vec3) for further processing. Gamma encoding is done at the end.
static const char* kBlinnPhong = R"(
    // Fix 1: Negate lightDir so it points TOWARD the light source (not from light)
    vec3 _L = normalize(-u_lightDir);
    vec3 _V = normalize(u_cameraPos - v_worldPos);
    vec3 _H = normalize(_L + _V);
    float _NdotL = max(dot(N, _L), 0.0);
    float _NdotH = max(dot(N, _H), 0.0);
    vec3 _spec = u_lightColor * pow(_NdotH, u_shininess) * 0.5 * _NdotL;
    // Output linear color, leave gamma encoding to the end
    vec3 linearColor = albedo.rgb * (u_ambient + u_lightColor * _NdotL) + _spec;
)";

// Bone matrix fetch from RGBA32F texture.
// Requires: uniform sampler2D u_boneTex; builtin gl_InstanceID.
static const char* kBoneTexFetch = R"(
mat4 getBoneMatrix(int boneIdx) {
    ivec2 base = ivec2(boneIdx * 4, gl_InstanceID);
    vec4 c0 = texelFetch(u_boneTex, base + ivec2(0, 0), 0);
    vec4 c1 = texelFetch(u_boneTex, base + ivec2(1, 0), 0);
    vec4 c2 = texelFetch(u_boneTex, base + ivec2(2, 0), 0);
    vec4 c3 = texelFetch(u_boneTex, base + ivec2(3, 0), 0);
    return mat4(c0, c1, c2, c3);
}
)";

// Reconstruct mat4 from packed 3-column per-instance attributes.
// Requires: vec4 i_modelCol0/1/2. Writes: mat4 model.
static const char* kPackedModel = R"(
    mat4 model = mat4(
        vec4(i_modelCol0.xyz, 0.0),
        vec4(i_modelCol1.xyz, 0.0),
        vec4(i_modelCol2.xyz, 0.0),
        vec4(i_modelCol0.w, i_modelCol1.w, i_modelCol2.w, 1.0)
    );
)";

// Tangent-space normal map (V2 optimized — bitangent reconstructed in FS).
// Saves 1 vec3 varying (12 bytes/vertex) by only passing v_tangent (vec4).
// The .w component carries the handedness sign for correct bitangent reconstruction:
//   B = cross(N, T) * handedness
//
// Requires (VS): a_tangent (vec4, location 4), v_normal computed
// Requires (FS): v_tangent (vec4), v_normal (vec3), v_uv (vec2),
//                uniform sampler2D u_normalMap
static const char* kNormalMapApplyV2 = R"(
    vec3 _tanN = texture(u_normalMap, v_uv).rgb * 2.0 - 1.0;
    vec3 N = normalize(v_normal);
    vec3 T = normalize(v_tangent.xyz);
    float handedness = v_tangent.w;
    vec3 B = cross(N, T) * handedness;
    mat3 _TBN = mat3(T, B, N);
    N = normalize(_TBN * _tanN);
)";

// Shadow normal offset in vertex shader.
// Shifts the shadow lookup point along the surface normal to prevent acne.
// Requires: vec4 shadowWorldPos declared before this chunk,
//           v_normal (vec3) already computed,
//           uniform float u_shadowNormalBias.
static const char* kShadowNormalOffset = R"(
    shadowWorldPos.xyz += v_normal * u_shadowNormalBias;
)";

// 16-tap Poisson PCF shadow (single shadow map, non-CSM path).
// Manual comparison, GL_NEAREST depth texture. Spread radius = 6 texels.
//
// Requires: uniform sampler2D u_shadowMap; varying v_lightSpacePos;
//           uniform float u_shadowBias.
static const char* kShadowPCF16 = R"(
float ShadowPCF(vec4 lightSpacePos) {
    vec3 proj = lightSpacePos.xyz / lightSpacePos.w;
    proj = proj * 0.5 + 0.5;
    if (proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0 || proj.z > 1.0)
        return 1.0;
    float currentDepth = proj.z - u_shadowBias;
    vec2 texelSize = 1.0 / vec2(textureSize(u_shadowMap, 0));
    float shadow = 0.0;
    vec2 offsets[16] = vec2[](
        vec2(-0.94201624, -0.39906216), vec2( 0.94558609, -0.76890725),
        vec2(-0.09418410, -0.92938870), vec2( 0.34495938,  0.29387760),
        vec2(-0.91588581,  0.45771433), vec2(-0.81544232,  0.87926464),
        vec2(-0.38267543,  0.27676845), vec2( 0.97484398,  0.05646353),
        vec2( 0.44323325, -0.97511554), vec2( 0.53742981, -0.47373420),
        vec2(-0.26496908, -0.41893023), vec2( 0.79197514,  0.19090188),
        vec2(-0.24188840,  0.99783391), vec2(-0.81109656,  0.46607964),
        vec2( 0.36748066,  0.50149412), vec2(-0.69397259, -0.44326389)
    );
    for (int i = 0; i < 16; ++i) {
        float depth = texture(u_shadowMap, proj.xy + offsets[i] * texelSize * 6.0).r;
        shadow += (currentDepth <= depth) ? 1.0 : 0.0;
    }
    return shadow / 16.0;
}
)";

// =========================================================================
//  CSM: Cascaded Shadow Map sampling (Unity URP-equivalent)
//
//  Cascade selection strategy:
//    1. Compute view-space depth from viewProj (cheap: just .w component)
//    2. Compare against u_cascadeSplits to find the tightest cascade
//    3. Transform world position by the selected cascade's VP matrix
//    4. Map UV into the 2×2 atlas tile
//    5. Apply 16-tap Poisson PCF with 3-texel spread per cascade
//    6. Optionally blend between adjacent cascades at boundaries
//
//  Atlas layout (2×2 grid):
//    ┌──────┬──────┐
//    │  C0  │  C1  │   C0 = nearest (highest detail)
//    ├──────┼──────┤   C3 = farthest (lowest detail)
//    │  C2  │  C3  │
//    └──────┴──────┘
//
//  Requires:
//    - uniform sampler2D u_shadowMap (atlas texture)
//    - FrameData UBO with: u_lightVP (cascade 0), u_cascadeVP[3] (cascades 1-3),
//      u_cascadeSplits (vec4), u_cascadeCount (float), u_shadowBias
//    - v_worldPos (vec3) from vertex shader
//    - u_viewProj (mat4) from FrameData (for depth computation)
// =========================================================================
static const char* kShadowCSM = R"(
// Atlas UV offset for each cascade (2x2 grid)
const vec2 kCascadeOffset[4] = vec2[](
    vec2(0.0, 0.0),    // cascade 0: top-left
    vec2(0.5, 0.0),    // cascade 1: top-right
    vec2(0.0, 0.5),    // cascade 2: bottom-left
    vec2(0.5, 0.5)     // cascade 3: bottom-right
);
const float kAtlasScale = 0.5;

// Get cascade VP matrix by index (cascade 0 = u_lightVP, 1-3 = u_cascadeVP[])
mat4 getCascadeVP(int idx) {
    if (idx == 0) return u_lightVP;
    return u_cascadeVP[idx - 1];
}

// 16-tap Poisson PCF within a single cascade tile.
// Uses a Poisson disk pattern with 3-texel spread radius for smooth shadow
// edges without the blocky/mosaic appearance of the grid pattern.
float ShadowPCFCascade(vec3 worldPos, int cascadeIdx) {
    mat4 vp = getCascadeVP(cascadeIdx);
    vec4 lsPos = vp * vec4(worldPos, 1.0);
    vec3 proj = lsPos.xyz / lsPos.w;
    proj = proj * 0.5 + 0.5;

    // Discard fragments outside the cascade frustum
    if (proj.x < 0.0 || proj.x > 1.0 ||
        proj.y < 0.0 || proj.y > 1.0 ||
        proj.z > 1.0)
        return 1.0;

    // Map to atlas tile
    vec2 atlasUV = proj.xy * kAtlasScale + kCascadeOffset[cascadeIdx];
    float currentDepth = proj.z - u_shadowBias;

    // Full atlas texel size
    vec2 texelSize = 1.0 / vec2(textureSize(u_shadowMap, 0));

    // 16-tap Poisson disk PCF, spread = 3 texels
    vec2 poissonDisk[16] = vec2[](
        vec2(-0.94201624, -0.39906216), vec2( 0.94558609, -0.76890725),
        vec2(-0.09418410, -0.92938870), vec2( 0.34495938,  0.29387760),
        vec2(-0.91588581,  0.45771433), vec2(-0.81544232,  0.87926464),
        vec2(-0.38267543,  0.27676845), vec2( 0.97484398,  0.05646353),
        vec2( 0.44323325, -0.97511554), vec2( 0.53742981, -0.47373420),
        vec2(-0.26496908, -0.41893023), vec2( 0.79197514,  0.19090188),
        vec2(-0.24188840,  0.99783391), vec2(-0.81109656,  0.46607964),
        vec2( 0.36748066,  0.50149412), vec2(-0.69397259, -0.44326389)
    );
    float shadow = 0.0;
    for (int i = 0; i < 16; ++i) {
        vec2 offset = poissonDisk[i] * texelSize * 3.0;
        float depth = texture(u_shadowMap, atlasUV + offset).r;
        shadow += (currentDepth <= depth) ? 1.0 : 0.0;
    }
    return shadow / 16.0;
}

// Main CSM sampling function.
// Returns shadow factor [0,1] where 1 = fully lit, 0 = fully shadowed.
float ShadowCSM(vec3 worldPos) {
    // Compute view-space depth via the main camera viewProj.
    // For perspective projection, clip.w = -viewZ. We want positive depth.
    float depth = (u_viewProj * vec4(worldPos, 1.0)).w;

    // Select cascade by comparing depth against split boundaries.
    // u_cascadeSplits.xyzw = far Z of cascade 0, 1, 2, 3.
    int cascade = int(u_cascadeCount) - 1;  // default: last cascade
    for (int i = 0; i < int(u_cascadeCount); ++i) {
        if (depth < u_cascadeSplits[i]) {
            cascade = i;
            break;
        }
    }

    float shadow = ShadowPCFCascade(worldPos, cascade);

    // --- Cascade boundary blending ---
    // Blend between adjacent cascades near the split boundary to avoid
    // visible seams. Blend zone = 10% of current cascade's range.
    if (cascade < int(u_cascadeCount) - 1) {
        float cascadeNear = (cascade > 0) ? u_cascadeSplits[cascade - 1] : 0.0;
        float cascadeFar  = u_cascadeSplits[cascade];
        float cascadeRange = cascadeFar - cascadeNear;
        float blendZone = cascadeRange * 0.1;
        float distToEdge = cascadeFar - depth;

        if (distToEdge < blendZone) {
            float nextShadow = ShadowPCFCascade(worldPos, cascade + 1);
            float blendFactor = distToEdge / blendZone;
            shadow = mix(nextShadow, shadow, blendFactor);
        }
    }

    return shadow;
}
)";

// =========================================================================
//  Debug: Cascade visualization overlay
//
//  Colors each fragment by its cascade index for debugging.
//  Usage: call after computing fragColor, multiplies by cascade tint.
//
//  Requires: v_worldPos, u_viewProj, u_cascadeSplits, u_cascadeCount
// =========================================================================
static const char* kCSMDebugColors = R"(
vec3 CSMDebugTint(vec3 worldPos) {
    float depth = (u_viewProj * vec4(worldPos, 1.0)).w;
    vec3 colors[4] = vec3[](
        vec3(1.0, 0.3, 0.3),   // cascade 0: red (nearest)
        vec3(0.3, 1.0, 0.3),   // cascade 1: green
        vec3(0.3, 0.3, 1.0),   // cascade 2: blue
        vec3(1.0, 1.0, 0.3)    // cascade 3: yellow (farthest)
    );
    for (int i = 0; i < int(u_cascadeCount); ++i) {
        if (depth < u_cascadeSplits[i]) return colors[i];
    }
    return colors[int(u_cascadeCount) - 1];
}
)";

// Gamma decode: sRGB → linear for texture sampling.
static const char* kGammaDecode = R"(
vec3 ApplyGammaDecode(vec3 srgb) {
    return pow(srgb, vec3(2.2));
}
)";

// Gamma encode: linear → sRGB for final output.
static const char* kGammaEncode = R"(
vec3 ApplyGammaEncode(vec3 linearRGB) {
    return pow(linearRGB, vec3(1.0 / 2.2));
}
)";

} // namespace ShaderChunks
} // namespace spt3d
