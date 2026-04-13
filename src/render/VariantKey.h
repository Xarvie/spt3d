#pragma once

#include <cstdint>
#include <string>

namespace spt3d {

// =========================================================================
//  VariantKey — shader variant configuration descriptor
//
//  v2 Final: Bit-packed uint16_t (7-bit active, 9-bit reserved).
//  Each unique VariantKey produces one compiled shader program via
//  ShaderAssembler. Results are cached so identical variants share
//  the same ShaderHandle.
//
//  Bit layout:
//    [15:7] reserved (must be 0)
//    [6]    alphaTest
//    [5]    shadowReceive
//    [4]    normalMap
//    [3:2]  PassType      (ForwardLit=0, Unlit=1, DepthOnly=2)
//    [1:0]  MeshType      (Static=0, Skinned=1, Instanced=2, SkinnedInst=3)
// =========================================================================

enum class MeshType : uint8_t {
    Static = 0,
    Skinned,
    Instanced,
    SkinnedInstanced,
    Count = 4
};

enum class PassType : uint8_t {
    ForwardLit = 0,
    ForwardUnlit,
    DepthOnly,
    Count = 3
};

class VariantKey {
public:
    uint16_t bits = 0;

    constexpr VariantKey() = default;

    constexpr VariantKey(MeshType m, PassType p,
                         bool nmap, bool shw, bool alpha)
        : bits((static_cast<uint16_t>(alpha) << 6) |
               (static_cast<uint16_t>(shw)    << 5) |
               (static_cast<uint16_t>(nmap)   << 4) |
               (static_cast<uint16_t>(p)      << 2) |
               static_cast<uint16_t>(m)) {}

    bool operator==(const VariantKey& o) const { return bits == o.bits; }
    bool operator!=(const VariantKey& o) const { return bits != o.bits; }

    MeshType mesh() const {
        return static_cast<MeshType>(bits & 0x3);
    }
    PassType pass() const {
        return static_cast<PassType>((bits >> 2) & 0x3);
    }
    bool normalMap()     const { return (bits >> 4) & 1; }
    bool shadowReceive() const { return (bits >> 5) & 1; }
    bool alphaTest()     const { return (bits >> 6) & 1; }

    void setMesh(MeshType m)         { bits = (bits & ~0x3u)       | static_cast<uint16_t>(m); }
    void setPass(PassType p)         { bits = (bits & ~0xCu)       | (static_cast<uint16_t>(p) << 2); }
    void setNormalMap(bool v)        { bits = (bits & ~0x10u)      | (static_cast<uint16_t>(v) << 4); }
    void setShadowReceive(bool v)    { bits = (bits & ~0x20u)      | (static_cast<uint16_t>(v) << 5); }
    void setAlphaTest(bool v)        { bits = (bits & ~0x40u)      | (static_cast<uint16_t>(v) << 6); }
};

struct VariantKeyHash {
    size_t operator()(const VariantKey& k) const { return k.bits; }
};

// =========================================================================
//  Derived property helpers (no storage overhead)
// =========================================================================

inline bool isSkinned(const VariantKey& k) {
    auto m = k.mesh();
    return m == MeshType::Skinned || m == MeshType::SkinnedInstanced;
}

inline bool isInstanced(const VariantKey& k) {
    auto m = k.mesh();
    return m == MeshType::Instanced || m == MeshType::SkinnedInstanced;
}

inline bool isForwardLit(const VariantKey& k) { return k.pass() == PassType::ForwardLit; }
inline bool isDepthOnly(const VariantKey& k)  { return k.pass() == PassType::DepthOnly; }
inline bool needsLighting(const VariantKey& k) { return k.pass() == PassType::ForwardLit; }
inline bool isShadowCasting(const VariantKey& k) { return isDepthOnly(k); }

inline std::string variantName(const VariantKey& key) {
    const char* meshNames[] = {"Static", "Skinned", "Instanced", "SkinnedInst"};
    const char* passNames[] = {"Lit", "Unlit", "Depth"};
    std::string name = "Uber_";
    name += meshNames[static_cast<int>(key.mesh())];
    name += "_";
    name += passNames[static_cast<int>(key.pass())];
    if (key.normalMap())     name += "_Norm";
    if (key.shadowReceive()) name += "_Shw";
    if (key.alphaTest())     name += "_Alpha";
    return name;
}

// =========================================================================
//  Preset variant keys — cover all 12 existing builtin shaders + extras
// =========================================================================

namespace VariantPresets {

constexpr VariantKey OpaqueLit{MeshType::Static, PassType::ForwardLit, false, true, false};
constexpr VariantKey OpaqueLitNormalMap{MeshType::Static, PassType::ForwardLit, true, true, false};
constexpr VariantKey Unlit{MeshType::Static, PassType::ForwardUnlit, false, false, false};
constexpr VariantKey FoliageAlpha{MeshType::Static, PassType::ForwardLit, false, true, true};

constexpr VariantKey SkinnedLit{MeshType::Skinned, PassType::ForwardLit, false, true, false};
constexpr VariantKey SkinnedLitNormal{MeshType::Skinned, PassType::ForwardLit, true, true, false};
constexpr VariantKey SkinnedInstancedLit{MeshType::SkinnedInstanced, PassType::ForwardLit, false, true, false};
constexpr VariantKey SkinnedInstancedLitNormal{MeshType::SkinnedInstanced, PassType::ForwardLit, true, true, false};

constexpr VariantKey InstancedLit{MeshType::Instanced, PassType::ForwardLit, false, true, false};
constexpr VariantKey StaticInstancedLit{MeshType::Instanced, PassType::ForwardLit, false, true, true};

constexpr VariantKey StaticDepth{MeshType::Static, PassType::DepthOnly, false, false, false};
constexpr VariantKey InstancedShadowDepth{MeshType::SkinnedInstanced, PassType::DepthOnly, false, false, false};
constexpr VariantKey StaticInstancedShadowDepth{MeshType::Instanced, PassType::DepthOnly, false, false, true};

// Unlit variants: Sprite (2D/HUD) and FlatColor (debug) produce identical shaders.
constexpr VariantKey FlatColorVariant{MeshType::Static, PassType::ForwardUnlit, false, false, false};
constexpr VariantKey Sprite{MeshType::Static, PassType::ForwardUnlit, false, false, false};
static_assert(FlatColorVariant.bits == Sprite.bits,
              "Sprite and FlatColorVariant must be the same variant");

} // namespace VariantPresets

} // namespace spt3d
