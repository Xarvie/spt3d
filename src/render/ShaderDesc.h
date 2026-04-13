// spt3d/src/render/ShaderDesc.h — Shader program descriptor
// [THREAD: main] — All shader creation happens on the main thread.
//
// ShaderDesc is a plain-data recipe for creating a GPU shader program.
// It carries vertex/fragment source, uniform declarations, and sampler
// bindings — everything GPUDevice::createShader() needs.
//
// All shaders target #version 300 es (OpenGL ES 3.0 / WebGL2).
// Built-in shaders are now assembled by ShaderAssembler (VariantKey-driven).
//
// Uniform binding model:
//   Each UniformDecl names a uniform and its type. GPUDevice queries
//   locations at link time and caches them. The Material system references
//   uniforms by index into the declaration array — no string lookups at
//   draw time.
//
// Attribute convention (fixed locations via layout qualifier):
//   Location 0-7:   Standard 3D attributes
//     location 0 = a_position   (vec3)
//     location 1 = a_normal     (vec3)
//     location 2 = a_uv0        (vec2)
//     location 3 = a_color0     (vec4)
//     location 4 = a_tangent    (vec4)
//     location 5 = a_uv1        (vec2)
//     location 6 = a_color1     (vec4)
//     location 7 = a_bitangent  (vec3)
//
//   Location 8-11:  Skinning attributes
//     location 8 = a_joints0    (uvec4)  — integer attribute (glVertexAttribIPointer)
//     location 9 = a_joints1    (uvec4)
//     location 10 = a_weights0  (vec4)
//     location 11 = a_weights1  (vec4)
//
//   Location 12-15: Dynamic reuse zone (never used simultaneously)
//     - 3D Instancing (InstancedSkinned shader):
//       location 12 = i_modelCol0  (vec4)  — packed col0.xyz + translation.x
//       location 13 = i_modelCol1  (vec4)  — packed col1.xyz + translation.y
//       location 14 = i_modelCol2  (vec4)  — packed col2.xyz + translation.z
//       location 15 = i_color      (vec4)  — per-instance RGBA tint
//
//   Note: VertexSem values 0-15 map directly to locations.
//   VertexSem values 20+ (InstModelCol0, etc.) are semantic aliases
//   that map to the dynamic reuse zone (12-15) via GetLocationForSemantic().
//   See VertexLayout.h for the mapping function.
//
//   All locations are within WebGL2's 16 attribute limit (GL_MAX_VERTEX_ATTRIBS >= 16).
#pragma once

#include "../RenderEnums.h"
#include "../Types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace spt3d {

// =========================================================================
//  Uniform type enum
// =========================================================================

enum class UniformType : uint8_t {
    Float = 0,
    Vec2,
    Vec3,
    Vec4,
    Int,
    IVec2,
    IVec3,
    IVec4,
    Mat3,
    Mat4,
    Sampler2D,
    Count
};

/// Returns byte size of one element for a given UniformType.
/// Sampler2D returns 4 (stored as int texture-unit index).
inline uint32_t UniformTypeSize(UniformType t) {
    switch (t) {
        case UniformType::Float:     return 4;
        case UniformType::Vec2:      return 8;
        case UniformType::Vec3:      return 12;
        case UniformType::Vec4:      return 16;
        case UniformType::Int:       return 4;
        case UniformType::IVec2:     return 8;
        case UniformType::IVec3:     return 12;
        case UniformType::IVec4:     return 16;
        case UniformType::Mat3:      return 36;
        case UniformType::Mat4:      return 64;
        case UniformType::Sampler2D: return 4;
        default:                     return 0;
    }
}

// =========================================================================
//  Uniform declaration
// =========================================================================

struct UniformDecl {
    std::string name;
    UniformType type      = UniformType::Float;
    uint16_t    arraySize = 1;  // 1 = scalar, >1 = array (e.g. u_skinMatrix[56])
    UniformSemantic semantic = UniformSemantic::None;
};

// =========================================================================
//  ShaderDesc — recipe for GPUDevice::createShader()
// =========================================================================

struct ShaderDesc {
    std::string              name;
    std::string              vertexSource;
    std::string              fragmentSource;
    std::vector<UniformDecl> uniforms;
};

// =========================================================================
//  Texture descriptor (for GPUDevice::createTexture)
// =========================================================================

struct TexDesc {
    int     width    = 0;
    int     height   = 0;
    Fmt     format   = Fmt::RGBA8;
    Filter  minFilter = Filter::Linear;
    Filter  magFilter = Filter::Linear;
    Wrap    wrapS    = Wrap::Repeat;
    Wrap    wrapT    = Wrap::Repeat;
    bool    genMips  = true;
    const void* pixels = nullptr;  // initial data (can be null for empty texture)
};

// =========================================================================
//  Render target descriptor (for GPUDevice::createRT)
// =========================================================================

struct RTDesc {
    int  width      = 0;
    int  height     = 0;
    Fmt  colorFmt   = Fmt::RGBA8;
    Fmt  depthFmt   = Fmt::D24S8;
    bool hasColor   = true;
    bool hasDepth   = true;
    int  msaa       = 0;    // 0 = no MSAA (ES3.0 has limited MSAA support)
};

} // namespace spt3d
