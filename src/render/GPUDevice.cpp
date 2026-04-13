// spt3d/src/render/GPUDevice.cpp — OpenGL ES 3.0 resource manager implementation
// [THREAD: main]
//
// All OpenGL calls are isolated to this file. The rest of the engine
// interacts with GPU resources exclusively through Handles.

#include "GPUDevice.h"
#include "ShaderDesc.h"
#include "ShaderChunks.h"
#include "VertexLayout.h"
#include "InstanceData.h"
#include "../Handle.h"
#include "../Types.h"
#include "../resource/MeshData.h"
#include "../resource/TextureData.h"

#ifdef __EMSCRIPTEN__
#include <GLES3/gl3.h>
#else
#include "../glad/glad.h"
#endif

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace spt3d {

// =========================================================================
//  Internal GL resource structs (never exposed in headers)
// =========================================================================

struct GlMesh {
    GLuint   vao         = 0;
    GLuint   vbo[4]      = {};      // one per vertex slot
    GLuint   ibo         = 0;
    uint32_t vertexCount = 0;
    uint32_t indexCount   = 0;
    uint32_t maxVertices  = 0;      // capacity for dynamic meshes
    uint32_t maxIndices   = 0;
    uint32_t stride[4]    = {};
    bool     is32bit      = false;
    bool     isDynamic    = false;
    uint8_t  slotMask     = 0;
    uint8_t  subMeshCount = 0;

    // Sub-mesh metadata (up to 255 sub-meshes — more than enough)
    struct SubMeshInfo {
        uint32_t indexOffset = 0;
        uint32_t indexCount  = 0;
        uint32_t baseVertex  = 0;
    };
    std::vector<SubMeshInfo> subMeshes;
};

struct GlTexture {
    GLuint id     = 0;
    int    width  = 0;
    int    height = 0;
    Fmt    format = Fmt::RGBA8;
    bool   hasMips = false;
};

struct GlShader {
    GLuint program = 0;
    std::string name;

    // Cached uniform locations, indexed by UniformDecl order.
    struct UniformInfo {
        GLint       location  = -1;
        UniformType type      = UniformType::Float;
        uint16_t    arraySize = 1;
        std::string name;
        UniformSemantic semantic = UniformSemantic::None;
    };
    std::vector<UniformInfo> uniforms;
};

struct GlRenderTarget {
    GLuint fbo          = 0;
    GLuint colorTex     = 0;
    GLuint depthRbo     = 0;
    GLuint depthTex     = 0;   // only if depth is sampled
    int    width        = 0;
    int    height       = 0;
    Fmt    colorFmt     = Fmt::RGBA8;
    Fmt    depthFmt     = Fmt::D24S8;
    bool   hasColor     = true;
    bool   hasDepth     = true;

    // If we exposed the color attachment as a TexHandle, store it.
    TexHandle colorTexHandle;
};

struct GlUBO {
    GLuint bufferId = 0;
    uint32_t sizeBytes = 0;
};

// =========================================================================
//  GL state cache
// =========================================================================

struct GlStateCache {
    // Current bindings
    GLuint  boundProgram   = 0;
    GLuint  boundVao       = 0;
    GLuint  boundFbo       = 0;
    GLuint  boundTextures[8] = {};
    GLenum  activeTexUnit  = GL_TEXTURE0;

    // Render state
    BlendMode currentBlend    = BlendMode::Disabled;
    CullFace  currentCull     = CullFace::Back;
    DepthFunc currentDepthFunc = DepthFunc::Less;
    bool      currentDepthWrite = true;
    bool      currentDepthTest  = true;
    bool      currentColorWrite = true;
    float     currentLineWidth  = 1.0f;

    // Viewport / scissor
    int  vpX = 0, vpY = 0, vpW = 0, vpH = 0;
    int  scX = 0, scY = 0, scW = 0, scH = 0;
    bool scissorEnabled = false;

    void reset() { *this = GlStateCache{}; }
};

// =========================================================================
//  GL enum conversion helpers
// =========================================================================

namespace {

GLenum ToGlBlendSrc(BlendMode mode) {
    switch (mode) {
        case BlendMode::Alpha:       return GL_SRC_ALPHA;
        case BlendMode::Additive:    return GL_SRC_ALPHA;
        case BlendMode::Multiply:    return GL_DST_COLOR;
        case BlendMode::PremulAlpha: return GL_ONE;
        case BlendMode::Screen:      return GL_ONE;
        default:                     return GL_ONE;
    }
}

GLenum ToGlBlendDst(BlendMode mode) {
    switch (mode) {
        case BlendMode::Alpha:       return GL_ONE_MINUS_SRC_ALPHA;
        case BlendMode::Additive:    return GL_ONE;
        case BlendMode::Multiply:    return GL_ZERO;
        case BlendMode::PremulAlpha: return GL_ONE_MINUS_SRC_ALPHA;
        case BlendMode::Screen:      return GL_ONE_MINUS_SRC_COLOR;
        default:                     return GL_ZERO;
    }
}

GLenum ToGlDepthFunc(DepthFunc f) {
    switch (f) {
        case DepthFunc::Less:    return GL_LESS;
        case DepthFunc::LEqual:  return GL_LEQUAL;
        case DepthFunc::Greater: return GL_GREATER;
        case DepthFunc::GEqual:  return GL_GEQUAL;
        case DepthFunc::Equal:   return GL_EQUAL;
        case DepthFunc::Always:  return GL_ALWAYS;
        case DepthFunc::Never:   return GL_NEVER;
        default:                 return GL_LESS;
    }
}

GLenum ToGlCullFace(CullFace c) {
    switch (c) {
        case CullFace::None:  return 0;
        case CullFace::Back:  return GL_BACK;
        case CullFace::Front: return GL_FRONT;
        default:              return 0;
    }
}

GLenum ToGlWrap(Wrap w) {
    switch (w) {
        case Wrap::Repeat: return GL_REPEAT;
        case Wrap::Clamp:  return GL_CLAMP_TO_EDGE;
        case Wrap::Mirror: return GL_MIRRORED_REPEAT;
        default:           return GL_REPEAT;
    }
}

GLenum ToGlMinFilter(Filter f) {
    switch (f) {
        case Filter::Nearest:    return GL_NEAREST;
        case Filter::Linear:     return GL_LINEAR;
        case Filter::MipNearest: return GL_NEAREST_MIPMAP_NEAREST;
        case Filter::MipLinear:  return GL_LINEAR_MIPMAP_LINEAR;
        default:                 return GL_LINEAR;
    }
}

GLenum ToGlMagFilter(Filter f) {
    // Mag filter does not support mipmap modes
    switch (f) {
        case Filter::Nearest:    return GL_NEAREST;
        default:                 return GL_LINEAR;
    }
}

struct GlFormatInfo {
    GLenum internalFormat;
    GLenum format;
    GLenum type;
};

GlFormatInfo ToGlFormat(Fmt f) {
    switch (f) {
        case Fmt::R8:        return {GL_R8,       GL_RED,  GL_UNSIGNED_BYTE};
        case Fmt::RG8:       return {GL_RG8,      GL_RG,   GL_UNSIGNED_BYTE};
        case Fmt::RGB8:      return {GL_RGB8,     GL_RGB,  GL_UNSIGNED_BYTE};
        case Fmt::RGBA8:     return {GL_RGBA8,    GL_RGBA, GL_UNSIGNED_BYTE};
        case Fmt::SRGB8:     return {GL_SRGB8,    GL_RGB,  GL_UNSIGNED_BYTE};
        case Fmt::SRGB8A8:   return {GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE};
        case Fmt::R16F:      return {GL_R16F,     GL_RED,  GL_HALF_FLOAT};
        case Fmt::RG16F:     return {GL_RG16F,    GL_RG,   GL_HALF_FLOAT};
        case Fmt::RGBA16F:   return {GL_RGBA16F,  GL_RGBA, GL_HALF_FLOAT};
        case Fmt::R32F:      return {GL_R32F,     GL_RED,  GL_FLOAT};
        case Fmt::RG32F:     return {GL_RG32F,    GL_RG,   GL_FLOAT};
        case Fmt::RGBA32F:   return {GL_RGBA32F,  GL_RGBA, GL_FLOAT};
        case Fmt::R11G11B10F:return {GL_R11F_G11F_B10F, GL_RGB, GL_UNSIGNED_INT_10F_11F_11F_REV};
        case Fmt::Depth16:   return {GL_DEPTH_COMPONENT16,  GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT};
        case Fmt::Depth24:   return {GL_DEPTH_COMPONENT24,  GL_DEPTH_COMPONENT, GL_UNSIGNED_INT};
        case Fmt::D24S8:     return {GL_DEPTH24_STENCIL8,   GL_DEPTH_STENCIL,   GL_UNSIGNED_INT_24_8};
        case Fmt::D32F:      return {GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT};
        default:             return {GL_RGBA8,    GL_RGBA, GL_UNSIGNED_BYTE};
    }
}

GLenum ToGlDepthInternalFormat(Fmt f) {
    switch (f) {
        case Fmt::Depth16: return GL_DEPTH_COMPONENT16;
        case Fmt::Depth24: return GL_DEPTH_COMPONENT24;
        case Fmt::D24S8:   return GL_DEPTH24_STENCIL8;
        case Fmt::D32F:    return GL_DEPTH_COMPONENT32F;
        default:           return GL_DEPTH24_STENCIL8;
    }
}

// Vertex attribute setup: maps VertexType to GL parameters
struct GlAttrParams {
    GLint     components;
    GLenum    type;
    GLboolean normalized;
    bool      isInteger;
};

GlAttrParams ToGlAttrParams(VertexType vt) {
    switch (vt) {
        case VertexType::Float:       return {1, GL_FLOAT, GL_FALSE, false};
        case VertexType::Float2:      return {2, GL_FLOAT, GL_FALSE, false};
        case VertexType::Float3:      return {3, GL_FLOAT, GL_FALSE, false};
        case VertexType::Float4:      return {4, GL_FLOAT, GL_FALSE, false};
        case VertexType::UByte:       return {1, GL_UNSIGNED_BYTE, GL_FALSE, true};
        case VertexType::UByte2:      return {2, GL_UNSIGNED_BYTE, GL_FALSE, true};
        case VertexType::UByte3:      return {3, GL_UNSIGNED_BYTE, GL_FALSE, true};
        case VertexType::UByte4:      return {4, GL_UNSIGNED_BYTE, GL_FALSE, true};
        case VertexType::UByte4Norm:  return {4, GL_UNSIGNED_BYTE, GL_TRUE,  false};
        case VertexType::Short:       return {1, GL_SHORT, GL_FALSE, true};
        case VertexType::Short2:      return {2, GL_SHORT, GL_FALSE, true};
        case VertexType::Short4:      return {4, GL_SHORT, GL_FALSE, true};
        case VertexType::Short2Norm:  return {2, GL_SHORT, GL_TRUE,  false};
        case VertexType::Short4Norm:  return {4, GL_SHORT, GL_TRUE,  false};
        case VertexType::UInt:        return {1, GL_UNSIGNED_INT, GL_FALSE, true};
        case VertexType::UInt2:       return {2, GL_UNSIGNED_INT, GL_FALSE, true};
        case VertexType::UInt4:       return {4, GL_UNSIGNED_INT, GL_FALSE, true};
        case VertexType::Half:        return {1, GL_HALF_FLOAT, GL_FALSE, false};
        case VertexType::Half2:       return {2, GL_HALF_FLOAT, GL_FALSE, false};
        case VertexType::Half4:       return {4, GL_HALF_FLOAT, GL_FALSE, false};
        case VertexType::UInt1010102: return {4, GL_UNSIGNED_INT_2_10_10_10_REV, GL_TRUE, false};
        default:                      return {4, GL_FLOAT, GL_FALSE, false};
    }
}

#ifdef NDEBUG
inline void CheckGlError(const char*) {}
#else
inline void CheckGlError(const char* label) {
    GLenum err = glGetError();
    if (err != GL_NO_ERROR) {
        Log(LogLvl::Error, "[GPUDevice] GL error 0x%04X at %s", err, label);
    }
}
#endif

} // anonymous namespace

// =========================================================================
//  GPUDevice::Impl
// =========================================================================

struct GPUDevice::Impl {
    // Resource storage
    SlotMap<GlMesh>         meshes;
    SlotMap<GlTexture>      textures;
    SlotMap<GlShader>       shaders;
    SlotMap<GlRenderTarget> renderTargets;
    SlotMap<GlUBO>          ubos;

    // Handle allocators
    MeshHandleAlloc    meshAlloc;
    TexHandleAlloc     texAlloc;
    ShaderHandleAlloc  shaderAlloc;
    RTHandleAlloc      rtAlloc;
    UBOHandleAlloc     uboAlloc;

    // State
    GlStateCache cache;
    FrameStats   stats;
    bool         debugChecks = false;
    bool         initialized = false;

    // Currently bound shader (for uniform lookups)
    ShaderHandle currentShader;

    // Built-in resources (lazy-created)
    TexHandle    whiteTex;
    TexHandle    blackTex;
    TexHandle    normalTex;
    GLuint       dummyVao = 0;

    // -----------------------------------------------------------------
    //  Helpers
    // -----------------------------------------------------------------

    void setupVaoAttributes(GLuint vao, const GLuint vbo[4],
                            const VertexLayout& layout) {
      bindVao(vao);

        uint32_t attrCount = layout.attributeCount();
        const VertexAttr* attrs = layout.attributes();

        for (uint32_t i = 0; i < attrCount; ++i) {
            const VertexAttr& attr = attrs[i];
            GLuint loc = GetLocationForSemantic(attr.semantic);
            uint8_t slot = attr.slot;

            if (vbo[slot] == 0) continue;

            glBindBuffer(GL_ARRAY_BUFFER, vbo[slot]);

            auto params = ToGlAttrParams(attr.type);
            uint32_t stride = layout.stride(slot);

            glEnableVertexAttribArray(loc);
            if (params.isInteger) {
                glVertexAttribIPointer(loc, params.components, params.type,
                                       static_cast<GLsizei>(stride),
                                       reinterpret_cast<const void*>(
                                           static_cast<uintptr_t>(attr.offset)));
            } else {
                glVertexAttribPointer(loc, params.components, params.type,
                                      params.normalized,
                                      static_cast<GLsizei>(stride),
                                      reinterpret_cast<const void*>(
                                          static_cast<uintptr_t>(attr.offset)));
            }
        }

        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }

    GlShader* getBoundShader() {
        if (!currentShader.Valid()) return nullptr;
        return shaders.get(currentShader.value);
    }

    GLint getUniformLocation(uint16_t index) {
        auto* shader = getBoundShader();
        if (!shader) return -1;
        if (index >= shader->uniforms.size()) return -1;
        return shader->uniforms[index].location;
    }

    void bindTextureUnit(uint8_t unit, GLuint texId) {
        if (unit >= 8) return;
        if (cache.boundTextures[unit] == texId) return;
        GLenum glUnit = GL_TEXTURE0 + unit;
        if (cache.activeTexUnit != glUnit) {
            glActiveTexture(glUnit);
            cache.activeTexUnit = glUnit;
        }
        glBindTexture(GL_TEXTURE_2D, texId);
        cache.boundTextures[unit] = texId;
        stats.textureBinds++;
    }

    void bindVao(GLuint vao) {
        if (cache.boundVao == vao) return;
        glBindVertexArray(vao);
        cache.boundVao = vao;
        stats.vaoBinds++;
    }

    void bindFbo(GLuint fbo) {
        if (cache.boundFbo == fbo) return;
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        cache.boundFbo = fbo;
        stats.fboBinds++;
    }

    void bindProgram(GLuint program) {
        if (cache.boundProgram == program) return;
        glUseProgram(program);
        cache.boundProgram = program;
        stats.shaderBinds++;
    }

    TexHandle createSolidColorTexture(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        TexDesc desc;
        desc.width  = 1;
        desc.height = 1;
        desc.format = Fmt::RGBA8;
        desc.genMips = false;
        desc.minFilter = Filter::Nearest;
        desc.magFilter = Filter::Nearest;
        uint8_t pixel[4] = {r, g, b, a};
        desc.pixels = pixel;

        auto handle = texAlloc.allocate();
        GlTexture glTex;
        glTex.width  = 1;
        glTex.height = 1;
        glTex.format = Fmt::RGBA8;
        glTex.hasMips = false;

        glGenTextures(1, &glTex.id);
        glBindTexture(GL_TEXTURE_2D, glTex.id);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, pixel);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

        textures.insertAt(handle.value, std::move(glTex));
        stats.textureCount++;
        return handle;
    }
};

// =========================================================================
//  UniformValue factories
// =========================================================================

UniformValue UniformValue::Float(float v) {
    UniformValue u; u.type = UniformType::Float; u.data.f = v; return u;
}
UniformValue UniformValue::Vec2(float x, float y) {
    UniformValue u; u.type = UniformType::Vec2; u.data.v2[0] = x; u.data.v2[1] = y; return u;
}
UniformValue UniformValue::Vec3(float x, float y, float z) {
    UniformValue u; u.type = UniformType::Vec3; u.data.v3[0] = x; u.data.v3[1] = y; u.data.v3[2] = z; return u;
}
UniformValue UniformValue::Vec3(spt3d::Vec3 v) {
    return Vec3(v.x, v.y, v.z);
}
UniformValue UniformValue::Vec4(float x, float y, float z, float w) {
    UniformValue u; u.type = UniformType::Vec4;
    u.data.v4[0] = x; u.data.v4[1] = y; u.data.v4[2] = z; u.data.v4[3] = w;
    return u;
}
UniformValue UniformValue::Vec4(spt3d::Vec4 v) {
    return Vec4(v.x, v.y, v.z, v.w);
}
UniformValue UniformValue::Vec4(Color c) {
    return Vec4(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f);
}
UniformValue UniformValue::Int(int v) {
    UniformValue u; u.type = UniformType::Int; u.data.i = v; return u;
}
UniformValue UniformValue::Mat3(const spt3d::Mat3& m) {
    UniformValue u; u.type = UniformType::Mat3;
    std::memcpy(u.data.m3, glm::value_ptr(m), 9 * sizeof(float));
    return u;
}
UniformValue UniformValue::Mat4(const spt3d::Mat4& m) {
    UniformValue u; u.type = UniformType::Mat4;
    std::memcpy(u.data.m4, glm::value_ptr(m), 16 * sizeof(float));
    return u;
}
UniformValue UniformValue::Sampler(int unit) {
    UniformValue u; u.type = UniformType::Sampler2D; u.data.i = unit; return u;
}

// =========================================================================
//  GPUDevice public methods
// =========================================================================

GPUDevice::GPUDevice() : m_impl(std::make_unique<Impl>()) {}

GPUDevice::~GPUDevice() {
    if (m_impl && m_impl->initialized) {
        shutdown();
    }
}

bool GPUDevice::init() {
    if (m_impl->initialized) return true;

    // Verify GL context
    const char* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    if (!version) {
        Log(LogLvl::Error, "[GPUDevice] No valid GL context");
        return false;
    }
    Log(LogLvl::Info, "[GPUDevice] GL version: %s", version);

    const char* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    if (renderer) {
        Log(LogLvl::Info, "[GPUDevice] GL renderer: %s", renderer);
    }

    // [debug] Query and log device limits for mobile compatibility
    GLint maxVertexUniformVectors = 0;
    glGetIntegerv(GL_MAX_VERTEX_UNIFORM_VECTORS, &maxVertexUniformVectors);
    GLint maxVertexAttribs = 0;
    glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &maxVertexAttribs);
    GLint maxTextureSize = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTextureSize);
    Log(LogLvl::Info, "[GPUDevice] Limits: MAX_VERTEX_UNIFORM_VECTORS=%d, MAX_VERTEX_ATTRIBS=%d, MAX_TEXTURE_SIZE=%d",
        maxVertexUniformVectors, maxVertexAttribs, maxTextureSize);

    // Create dummy VAO for fullscreen draws (WebGL2 requires a bound VAO)
    glGenVertexArrays(1, &m_impl->dummyVao);

    // Initialize cache to match GL defaults
    m_impl->cache.reset();

    // Set initial GL state
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glDisable(GL_BLEND);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

#ifndef __EMSCRIPTEN__
    glDisable(GL_FRAMEBUFFER_SRGB);
#endif

    m_impl->initialized = true;
    Log(LogLvl::Info, "[GPUDevice] Initialized");
    return true;
}

void GPUDevice::shutdown() {
    if (!m_impl->initialized) return;

    Log(LogLvl::Info, "[GPUDevice] Shutting down...");

    // Destroy built-in textures
    if (m_impl->whiteTex.Valid())  { destroyTexture(m_impl->whiteTex);  m_impl->whiteTex  = kNullTex; }
    if (m_impl->blackTex.Valid())  { destroyTexture(m_impl->blackTex);  m_impl->blackTex  = kNullTex; }
    if (m_impl->normalTex.Valid()) { destroyTexture(m_impl->normalTex); m_impl->normalTex = kNullTex; }

    // Destroy all remaining user resources
    m_impl->meshes.forEach([](GlMesh& mesh) {
        if (mesh.vao) glDeleteVertexArrays(1, &mesh.vao);
        for (int i = 0; i < 4; ++i) {
            if (mesh.vbo[i]) glDeleteBuffers(1, &mesh.vbo[i]);
        }
        if (mesh.ibo) glDeleteBuffers(1, &mesh.ibo);
    });

    m_impl->textures.forEach([](GlTexture& tex) {
        if (tex.id) glDeleteTextures(1, &tex.id);
    });

    m_impl->shaders.forEach([](GlShader& shader) {
        if (shader.program) glDeleteProgram(shader.program);
    });

    m_impl->renderTargets.forEach([](GlRenderTarget& rt) {
        if (rt.fbo)      glDeleteFramebuffers(1, &rt.fbo);
        if (rt.colorTex) glDeleteTextures(1, &rt.colorTex);
        if (rt.depthRbo) glDeleteRenderbuffers(1, &rt.depthRbo);
        if (rt.depthTex && !rt.colorTexHandle.Valid()) {
            glDeleteTextures(1, &rt.depthTex);
        }
    });

    m_impl->ubos.forEach([](GlUBO& ubo) {
        if (ubo.bufferId) glDeleteBuffers(1, &ubo.bufferId);
    });

    if (m_impl->dummyVao) {
        glDeleteVertexArrays(1, &m_impl->dummyVao);
        m_impl->dummyVao = 0;
    }

    // Reset allocators and slot maps
    m_impl->meshAlloc.reset();
    m_impl->texAlloc.reset();
    m_impl->shaderAlloc.reset();
    m_impl->rtAlloc.reset();
    m_impl->uboAlloc.reset();

    // Reconstruct slot maps (clear all slots)
    m_impl->meshes        = SlotMap<GlMesh>{};
    m_impl->textures      = SlotMap<GlTexture>{};
    m_impl->shaders       = SlotMap<GlShader>{};
    m_impl->renderTargets = SlotMap<GlRenderTarget>{};
    m_impl->ubos          = SlotMap<GlUBO>{};

    m_impl->cache.reset();
    m_impl->currentShader = kNullShader;
    m_impl->stats = FrameStats{};
    m_impl->initialized = false;

    Log(LogLvl::Info, "[GPUDevice] Shutdown complete");
}

// =========================================================================
//  Mesh
// =========================================================================

MeshHandle GPUDevice::createMesh(const MeshData& data) {
    auto handle = m_impl->meshAlloc.allocate();
    GlMesh mesh;

    glGenVertexArrays(1, &mesh.vao);

    // Create VBOs per active slot
    const VertexLayout& layout = data.vertices.layout();
    mesh.slotMask = static_cast<uint8_t>(layout.slotMask());

    for (int slot = 0; slot < 4; ++slot) {
        uint32_t stride = layout.stride(slot);
        if (stride == 0) continue;

        const uint8_t* vdata = data.vertices.data(slot);
        uint32_t byteSize = data.vertices.byteSize(slot);
        if (!vdata || byteSize == 0) continue;

        glGenBuffers(1, &mesh.vbo[slot]);
        glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo[slot]);
        glBufferData(GL_ARRAY_BUFFER, byteSize, vdata, GL_STATIC_DRAW);
        mesh.stride[slot] = stride;
    }

    // IBO
    if (data.isIndexed()) {
        glGenBuffers(1, &mesh.ibo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh.ibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, data.indexBytes(),
                     data.indexData(), GL_STATIC_DRAW);
        mesh.is32bit = data.indices.is32bit();
    }

    mesh.vertexCount = data.vertexCount();
    mesh.indexCount  = data.indexCount();

    // Setup VAO
    m_impl->setupVaoAttributes(mesh.vao, mesh.vbo, layout);

    if (mesh.ibo) {
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh.ibo);
    }
    m_impl->bindVao(0);

    // [fix] Unbind GL_ARRAY_BUFFER to prevent state leakage.
    // Some drivers may have issues if GL_ARRAY_BUFFER remains bound
    // after VAO operations, especially when mixing static and dynamic meshes.
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    // Sub-meshes
    mesh.subMeshCount = static_cast<uint8_t>(data.subMeshCount());
    mesh.subMeshes.resize(data.subMeshCount());
    for (uint32_t i = 0; i < data.subMeshCount(); ++i) {
        const auto& sm = data.submeshes[i];
        mesh.subMeshes[i] = {sm.indexOffset, sm.indexCount, sm.baseVertex};
    }

    m_impl->meshes.insertAt(handle.value, std::move(mesh));
    m_impl->stats.meshCount++;

    CheckGlError("createMesh");
    return handle;
}

MeshHandle GPUDevice::createDynamicMesh(const VertexLayout& layout,
                                         uint32_t maxVertices,
                                         uint32_t maxIndices,
                                         bool use32bitIdx) {
    auto handle = m_impl->meshAlloc.allocate();
    GlMesh mesh;
    mesh.isDynamic   = true;
    mesh.maxVertices = maxVertices;
    mesh.maxIndices  = maxIndices;
    mesh.is32bit     = use32bitIdx;
    mesh.slotMask    = static_cast<uint8_t>(layout.slotMask());

    glGenVertexArrays(1, &mesh.vao);

    // Pre-allocate VBO for slot 0 (dynamic meshes typically use single slot)
    uint32_t stride0 = layout.stride(0);
    if (stride0 > 0) {
        glGenBuffers(1, &mesh.vbo[0]);
        glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo[0]);
        glBufferData(GL_ARRAY_BUFFER,
                     static_cast<GLsizeiptr>(stride0) * maxVertices,
                     nullptr, GL_DYNAMIC_DRAW);
        mesh.stride[0] = stride0;
    }

    // Pre-allocate IBO if indexed
    if (maxIndices > 0) {
        glGenBuffers(1, &mesh.ibo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh.ibo);
        size_t idxBytes = use32bitIdx ? maxIndices * 4 : maxIndices * 2;
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                     static_cast<GLsizeiptr>(idxBytes),
                     nullptr, GL_DYNAMIC_DRAW);
    }

    // Setup VAO
    m_impl->setupVaoAttributes(mesh.vao, mesh.vbo, layout);
    if (mesh.ibo) {
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh.ibo);
    }
    m_impl->bindVao(0);

    // [fix] Unbind GL_ARRAY_BUFFER to prevent state leakage.
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    m_impl->meshes.insertAt(handle.value, std::move(mesh));
    m_impl->stats.meshCount++;

    CheckGlError("createDynamicMesh");
    return handle;
}

void GPUDevice::updateDynamicMesh(MeshHandle h,
                                   const void* vertexData, uint32_t vertexCount,
                                   const void* indexData, uint32_t indexCount) {
    auto* mesh = m_impl->meshes.get(h.value);
    if (!mesh || !mesh->isDynamic) {
        Log(LogLvl::Warn, "[GPUDevice] updateDynamicMesh: invalid or non-dynamic handle");
        return;
    }

    // [fix] Hard bounds check — GPUDevice must not trust caller sizes.
    // A vertexCount exceeding maxVertices would overflow the pre-allocated
    // VBO, causing a driver crash or memory corruption.
    if (vertexCount > mesh->maxVertices) {
        Log(LogLvl::Error, "[GPUDevice] updateDynamicMesh: vertexCount %u exceeds capacity %u",
            vertexCount, mesh->maxVertices);
        return;
    }
    if (indexCount > mesh->maxIndices) {
        Log(LogLvl::Error, "[GPUDevice] updateDynamicMesh: indexCount %u exceeds capacity %u",
            indexCount, mesh->maxIndices);
        return;
    }

    bool needBindVao = (indexData && indexCount > 0 && mesh->ibo);
    if (needBindVao) {
      m_impl->bindVao(mesh->vao);
    }

    if (vertexData && vertexCount > 0 && mesh->vbo[0]) {
        uint32_t byteSize = mesh->stride[0] * vertexCount;
        GLsizeiptr capacity = static_cast<GLsizeiptr>(mesh->stride[0]) * mesh->maxVertices;

        glBindBuffer(GL_ARRAY_BUFFER, mesh->vbo[0]);
        glBufferData(GL_ARRAY_BUFFER, capacity, nullptr, GL_DYNAMIC_DRAW);
        glBufferSubData(GL_ARRAY_BUFFER, 0, byteSize, vertexData);
        mesh->vertexCount = vertexCount;
    }

    if (indexData && indexCount > 0 && mesh->ibo) {
        size_t idxBytes = mesh->is32bit ? indexCount * 4 : indexCount * 2;
        size_t capacity = mesh->is32bit ? mesh->maxIndices * 4 : mesh->maxIndices * 2;

        // IBO is already bound to VAO (we bound VAO above)
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh->ibo);
        // [fix #4] Buffer Orphaning for IBO
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                     static_cast<GLsizeiptr>(capacity), nullptr, GL_DYNAMIC_DRAW);
        glBufferSubData(GL_ELEMENT_ARRAY_BUFFER, 0,
                        static_cast<GLsizeiptr>(idxBytes), indexData);
        mesh->indexCount = indexCount;
    }

    // [fix] Unbind GL_ARRAY_BUFFER to prevent state leakage.
    // Important: this must be done AFTER VAO operations, as GL_ARRAY_BUFFER
    // is not part of VAO state but can affect subsequent operations.
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    CheckGlError("updateDynamicMesh");
}

void GPUDevice::destroyMesh(MeshHandle h) {
    auto* mesh = m_impl->meshes.get(h.value);
    if (!mesh) return;

    // Unbind if currently bound
    if (m_impl->cache.boundVao == mesh->vao) {
      m_impl->bindVao(0);
    }

    if (mesh->vao) glDeleteVertexArrays(1, &mesh->vao);
    for (int i = 0; i < 4; ++i) {
        if (mesh->vbo[i]) glDeleteBuffers(1, &mesh->vbo[i]);
    }
    if (mesh->ibo) glDeleteBuffers(1, &mesh->ibo);

    uint8_t newGen = m_impl->meshes.remove(h.value);
    if (newGen > 0) {
        m_impl->meshAlloc.recycle(h.Index(), newGen);
    }
    m_impl->stats.meshCount--;
}

bool GPUDevice::isMeshValid(MeshHandle h) const {
    return m_impl->meshes.isValid(h.value);
}

// =========================================================================
//  Texture
// =========================================================================

TexHandle GPUDevice::createTexture(const TexDesc& desc) {
    if (desc.width <= 0 || desc.height <= 0) {
        Log(LogLvl::Error, "[GPUDevice] createTexture: invalid dimensions %dx%d",
            desc.width, desc.height);
        return kNullTex;
    }

    auto handle = m_impl->texAlloc.allocate();
    GlTexture tex;
    tex.width  = desc.width;
    tex.height = desc.height;
    tex.format = desc.format;

    auto fmt = ToGlFormat(desc.format);

    glGenTextures(1, &tex.id);
    glBindTexture(GL_TEXTURE_2D, tex.id);

    glTexImage2D(GL_TEXTURE_2D, 0, fmt.internalFormat,
                 desc.width, desc.height, 0,
                 fmt.format, fmt.type, desc.pixels);

    if (desc.genMips && desc.pixels) {
        // [fix] WebGL2 does not support glGenerateMipmap on floating-point
        // textures (RGBA16F, RGBA32F, etc.) unless OES_texture_float_linear
        // is available. Skip mip generation for float formats to avoid
        // GL errors. Users needing float mipmaps should generate them
        // on the CPU or check for extension support.
        bool isFloat = FmtIsFloat(desc.format);
        if (!isFloat) {
            glGenerateMipmap(GL_TEXTURE_2D);
            tex.hasMips = true;
        } else {
            Log(LogLvl::Debug, "[GPUDevice] Skipping mipmap generation for float texture format");
        }
    }

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                    ToGlMinFilter(desc.genMips ? Filter::MipLinear : desc.minFilter));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER,
                    ToGlMagFilter(desc.magFilter));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, ToGlWrap(desc.wrapS));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, ToGlWrap(desc.wrapT));

    m_impl->textures.insertAt(handle.value, std::move(tex));
    m_impl->stats.textureCount++;

    CheckGlError("createTexture(desc)");
    return handle;
}

TexHandle GPUDevice::createTexture(const TextureData& data) {
    if (!data.valid()) {
        Log(LogLvl::Error, "[GPUDevice] createTexture: invalid TextureData");
        return kNullTex;
    }

    TexDesc desc;
    desc.width  = data.width;
    desc.height = data.height;
    desc.format = data.format;
    desc.pixels = data.data();
    desc.genMips = true;
    return createTexture(desc);
}

void GPUDevice::updateTexture(TexHandle h, int x, int y, int w, int hh,
                               const void* pixels, bool regenerateMips) {
    auto* tex = m_impl->textures.get(h.value);
    if (!tex || !pixels) return;

    auto fmt = ToGlFormat(tex->format);
    glBindTexture(GL_TEXTURE_2D, tex->id);
    glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, hh, fmt.format, fmt.type, pixels);

    // [fix] Only regenerate mips when explicitly requested.
    // Unconditional mip generation per updateTexture call was a severe
    // perf trap for video textures, dynamic text, and software cursors.
    if (regenerateMips && tex->hasMips) {
        glGenerateMipmap(GL_TEXTURE_2D);
    }

    CheckGlError("updateTexture");
}

void GPUDevice::destroyTexture(TexHandle h) {
    auto* tex = m_impl->textures.get(h.value);
    if (!tex) return;

    // Unbind from all units
    for (int i = 0; i < 8; ++i) {
        if (m_impl->cache.boundTextures[i] == tex->id) {
            m_impl->cache.boundTextures[i] = 0;
        }
    }

    if (tex->id) glDeleteTextures(1, &tex->id);

    uint8_t newGen = m_impl->textures.remove(h.value);
    if (newGen > 0) {
        m_impl->texAlloc.recycle(h.Index(), newGen);
    }
    m_impl->stats.textureCount--;
}

bool GPUDevice::isTextureValid(TexHandle h) const {
    return m_impl->textures.isValid(h.value);
}

// =========================================================================
//  Shader
// =========================================================================

ShaderHandle GPUDevice::createShader(const ShaderDesc& desc) {
    // Compile vertex shader
    GLuint vs = glCreateShader(GL_VERTEX_SHADER);
    const char* vsSrc = desc.vertexSource.c_str();
    glShaderSource(vs, 1, &vsSrc, nullptr);
    glCompileShader(vs);

    GLint success;
    glGetShaderiv(vs, GL_COMPILE_STATUS, &success);
    if (!success) {
        char info[1024];
        glGetShaderInfoLog(vs, sizeof(info), nullptr, info);
        Log(LogLvl::Error, "[GPUDevice] Shader '%s' VS compile error:\n%s",
            desc.name.c_str(), info);
        glDeleteShader(vs);
        return kNullShader;
    }

    // Compile fragment shader
    GLuint fs = glCreateShader(GL_FRAGMENT_SHADER);
    const char* fsSrc = desc.fragmentSource.c_str();
    glShaderSource(fs, 1, &fsSrc, nullptr);
    glCompileShader(fs);

    glGetShaderiv(fs, GL_COMPILE_STATUS, &success);
    if (!success) {
        char info[1024];
        glGetShaderInfoLog(fs, sizeof(info), nullptr, info);
        Log(LogLvl::Error, "[GPUDevice] Shader '%s' FS compile error:\n%s",
            desc.name.c_str(), info);
        glDeleteShader(vs);
        glDeleteShader(fs);
        return kNullShader;
    }

    // Link program
    GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);

    glGetProgramiv(program, GL_LINK_STATUS, &success);
    if (!success) {
        char info[1024];
        glGetProgramInfoLog(program, sizeof(info), nullptr, info);
        Log(LogLvl::Error, "[GPUDevice] Shader '%s' link error:\n%s",
            desc.name.c_str(), info);
        glDeleteShader(vs);
        glDeleteShader(fs);
        glDeleteProgram(program);
        return kNullShader;
    }

    // Shaders can be detached after linking
    glDetachShader(program, vs);
    glDetachShader(program, fs);
    glDeleteShader(vs);
    glDeleteShader(fs);

    // Build uniform info
    GlShader shader;
    shader.program = program;
    shader.name = desc.name;
    shader.uniforms.resize(desc.uniforms.size());

    for (size_t i = 0; i < desc.uniforms.size(); ++i) {
        const auto& decl = desc.uniforms[i];
        auto& info = shader.uniforms[i];
        info.name      = decl.name;
        info.type      = decl.type;
        info.arraySize = decl.arraySize;
        info.semantic = decl.semantic;
        info.location  = glGetUniformLocation(program, decl.name.c_str());

        if (info.location < 0) {
            Log(LogLvl::Debug, "[GPUDevice] Shader '%s': uniform '%s' not found "
                "(may be optimized out)", desc.name.c_str(), decl.name.c_str());
        }
    }

    // [v2] Also discover active uniforms NOT listed in desc.uniforms.
    // Uber shaders assembled by ShaderAssembler don't pre-declare uniforms,
    // so we must enumerate them from the linked GL program.
    {
        GLint activeCount = 0;
        glGetProgramiv(program, GL_ACTIVE_UNIFORMS, &activeCount);
        for (GLint u = 0; u < activeCount; ++u) {
            char nameBuf[64] = {};
            GLsizei nameLen = 0;
            GLint size = 0;
            GLenum glType = 0;
            glGetActiveUniform(program, static_cast<GLuint>(u),
                               sizeof(nameBuf), &nameLen, &size, &glType, nameBuf);

            std::string uname(nameBuf);

            // Skip UBO block members (they start with "BlockName." prefix)
            if (uname.find('.') != std::string::npos) continue;

            // Check if already in our list
            bool found = false;
            for (auto& existing : shader.uniforms) {
                if (existing.name == uname) { found = true; break; }
            }
            if (found) continue;

            // New discovery — add to uniform list (semantic = None, will be resolved by kKnown)
            GLint loc = glGetUniformLocation(program, uname.c_str());
            GlShader::UniformInfo newInfo{};
            newInfo.name     = uname;
            newInfo.type     = UniformType::Float;
            newInfo.arraySize = static_cast<uint16_t>(std::max(size, 1));
            newInfo.semantic = UniformSemantic::None;
            newInfo.location = loc;
            shader.uniforms.push_back(std::move(newInfo));
        }
    }

    // Setup UBO block bindings for Uber Shader system.
    // WebGL 2.0 requires explicit glUniformBlockBinding() to associate
    // each uniform block name with a binding point index.
    // The actual buffer is bound later via glBindBufferBase() in Renderer.
    {
        static const struct { const char* name; uint8_t binding; } kUBOBlocks[] = {
            { "FrameData",           0 },
            { "MaterialData",        1 },
            { "SkinningData",        2 },
            { "PostFXData",          3 },
            { "ParticleEmitterData", 4 },
        };
        GLint numBlocks = 0;
        glGetProgramiv(program, GL_ACTIVE_UNIFORM_BLOCKS, &numBlocks);
        for (GLint b = 0; b < numBlocks; ++b) {
            char blockName[64] = {};
            glGetActiveUniformBlockName(program, static_cast<GLuint>(b),
                                         sizeof(blockName), nullptr, blockName);
            for (auto& ubo : kUBOBlocks) {
                if (strcmp(blockName, ubo.name) == 0) {
                    GLuint blockIdx = glGetUniformBlockIndex(program, ubo.name);
                    glUniformBlockBinding(program, blockIdx, ubo.binding);
                    break;
                }
            }
        }
    }

    auto handle = m_impl->shaderAlloc.allocate();
    m_impl->shaders.insertAt(handle.value, std::move(shader));
    m_impl->stats.shaderCount++;

    Log(LogLvl::Debug, "[GPUDevice] Shader '%s' created (%zu uniforms)",
        desc.name.c_str(), desc.uniforms.size());

    CheckGlError("createShader");
    return handle;
}

void GPUDevice::destroyShader(ShaderHandle h) {
    auto* shader = m_impl->shaders.get(h.value);
    if (!shader) return;

    if (m_impl->cache.boundProgram == shader->program) {
        glUseProgram(0);
        m_impl->cache.boundProgram = 0;
        m_impl->currentShader = kNullShader;
    }

    if (shader->program) glDeleteProgram(shader->program);

    uint8_t newGen = m_impl->shaders.remove(h.value);
    if (newGen > 0) {
        m_impl->shaderAlloc.recycle(h.Index(), newGen);
    }
    m_impl->stats.shaderCount--;
}

bool GPUDevice::isShaderValid(ShaderHandle h) const {
    return m_impl->shaders.isValid(h.value);
}

// =========================================================================
//  Render Target
// =========================================================================

RTHandle GPUDevice::createRT(const RTDesc& desc) {
    if (desc.width <= 0 || desc.height <= 0) {
        Log(LogLvl::Error, "[GPUDevice] createRT: invalid dimensions %dx%d",
            desc.width, desc.height);
        return kNullRT;
    }

    GlRenderTarget rt;
    rt.width    = desc.width;
    rt.height   = desc.height;
    rt.colorFmt = desc.colorFmt;
    rt.depthFmt = desc.depthFmt;
    rt.hasColor = desc.hasColor;
    rt.hasDepth = desc.hasDepth;

    glGenFramebuffers(1, &rt.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, rt.fbo);

    // Color attachment
    if (desc.hasColor) {
        auto fmt = ToGlFormat(desc.colorFmt);
        glGenTextures(1, &rt.colorTex);
        glBindTexture(GL_TEXTURE_2D, rt.colorTex);
        glTexImage2D(GL_TEXTURE_2D, 0, fmt.internalFormat,
                     desc.width, desc.height, 0,
                     fmt.format, fmt.type, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D, rt.colorTex, 0);
    } else {
        // [fix #4] Depth-only FBO (e.g. shadow map): must explicitly tell GL
        // there is no color buffer, otherwise some drivers report INCOMPLETE.
        GLenum none = GL_NONE;
        glDrawBuffers(1, &none);
        glReadBuffer(GL_NONE);
    }

    // Depth attachment
    if (desc.hasDepth) {
        GLenum depthInternal = ToGlDepthInternalFormat(desc.depthFmt);
        GLenum attachPoint = (desc.depthFmt == Fmt::D24S8)
                             ? GL_DEPTH_STENCIL_ATTACHMENT
                             : GL_DEPTH_ATTACHMENT;

        if (!desc.hasColor) {
            // [fix #4] For shadow maps, depth must be a TEXTURE (not renderbuffer)
            // so the shader can sample it via sampler2D / sampler2DShadow.
            GLenum depthFormat = (desc.depthFmt == Fmt::D24S8)
                                 ? GL_DEPTH_STENCIL : GL_DEPTH_COMPONENT;
            GLenum depthType;
            switch (desc.depthFmt) {
                case Fmt::Depth16: depthType = GL_UNSIGNED_SHORT; break;
                case Fmt::Depth24: depthType = GL_UNSIGNED_INT; break;
                case Fmt::D24S8:   depthType = GL_UNSIGNED_INT_24_8; break;
                case Fmt::D32F:    depthType = GL_FLOAT; break;
                default:           depthType = GL_UNSIGNED_INT_24_8; break;
            }

            glGenTextures(1, &rt.depthTex);
            glBindTexture(GL_TEXTURE_2D, rt.depthTex);
            glTexImage2D(GL_TEXTURE_2D, 0, depthInternal,
                         desc.width, desc.height, 0,
                         depthFormat, depthType, nullptr);
            // GL_NEAREST: each PCF tap reads one exact texel depth value (no
            // interpolation of depth values, which would corrupt comparisons).
            // Compare mode stays GL_NONE so the texture can also be visualized
            // with a regular sampler2D (DrawDepthDebug).
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glFramebufferTexture2D(GL_FRAMEBUFFER, attachPoint,
                                   GL_TEXTURE_2D, rt.depthTex, 0);
        } else {
            // Color+Depth: use renderbuffer for depth (cheaper, not sampled)
            glGenRenderbuffers(1, &rt.depthRbo);
            glBindRenderbuffer(GL_RENDERBUFFER, rt.depthRbo);
            glRenderbufferStorage(GL_RENDERBUFFER, depthInternal,
                                  desc.width, desc.height);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, attachPoint,
                                      GL_RENDERBUFFER, rt.depthRbo);
        }
    }

    // Validate
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        Log(LogLvl::Error, "[GPUDevice] createRT: framebuffer incomplete (0x%04X)",
            status);
        // [fix #5] Restore previous FBO binding before cleanup.
        // Without this, the driver's current FBO is a deleted object,
        // and all subsequent rendering goes to a zombie framebuffer.
        glBindFramebuffer(GL_FRAMEBUFFER, m_impl->cache.boundFbo);
        if (rt.fbo)      glDeleteFramebuffers(1, &rt.fbo);
        if (rt.colorTex) glDeleteTextures(1, &rt.colorTex);
        if (rt.depthRbo) glDeleteRenderbuffers(1, &rt.depthRbo);
        if (rt.depthTex) glDeleteTextures(1, &rt.depthTex);
        return kNullRT;
    }

    // Restore previous FBO binding
    glBindFramebuffer(GL_FRAMEBUFFER, m_impl->cache.boundFbo);

    // Register the color texture as a TexHandle so it can be sampled
    if (desc.hasColor) {
        auto texHandle = m_impl->texAlloc.allocate();
        GlTexture glTex;
        glTex.id     = rt.colorTex;
        glTex.width  = desc.width;
        glTex.height = desc.height;
        glTex.format = desc.colorFmt;
        m_impl->textures.insertAt(texHandle.value, std::move(glTex));
        rt.colorTexHandle = texHandle;
        m_impl->stats.textureCount++;
    }

    // Register depth texture as TexHandle for shadow sampling
    if (rt.depthTex && !desc.hasColor) {
        auto texHandle = m_impl->texAlloc.allocate();
        GlTexture glTex;
        glTex.id     = rt.depthTex;
        glTex.width  = desc.width;
        glTex.height = desc.height;
        glTex.format = desc.depthFmt;
        m_impl->textures.insertAt(texHandle.value, std::move(glTex));
        rt.colorTexHandle = texHandle;  // reuse field for depth-as-texture
        m_impl->stats.textureCount++;
    }

    auto handle = m_impl->rtAlloc.allocate();
    m_impl->renderTargets.insertAt(handle.value, std::move(rt));
    m_impl->stats.rtCount++;

    CheckGlError("createRT");
    return handle;
}

void GPUDevice::resizeRT(RTHandle h, int width, int height) {
    auto* rt = m_impl->renderTargets.get(h.value);
    if (!rt || width <= 0 || height <= 0) return;
    if (rt->width == width && rt->height == height) return;

    rt->width  = width;
    rt->height = height;

    if (rt->colorTex) {
        auto fmt = ToGlFormat(rt->colorFmt);
        glBindTexture(GL_TEXTURE_2D, rt->colorTex);
        glTexImage2D(GL_TEXTURE_2D, 0, fmt.internalFormat,
                     width, height, 0, fmt.format, fmt.type, nullptr);

        // Update the TexHandle's record too
        if (rt->colorTexHandle.Valid()) {
            auto* glTex = m_impl->textures.get(rt->colorTexHandle.value);
            if (glTex) {
                glTex->width  = width;
                glTex->height = height;
            }
        }
    }

    if (rt->depthRbo) {
        GLenum depthInternal = ToGlDepthInternalFormat(rt->depthFmt);
        glBindRenderbuffer(GL_RENDERBUFFER, rt->depthRbo);
        glRenderbufferStorage(GL_RENDERBUFFER, depthInternal, width, height);
    }

    if (rt->depthTex) {
        glBindTexture(GL_TEXTURE_2D, rt->depthTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24,
                     width, height, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_BYTE, nullptr);
    }

    CheckGlError("resizeRT");
}

void GPUDevice::destroyRT(RTHandle h) {
    auto* rt = m_impl->renderTargets.get(h.value);
    if (!rt) return;

    if (m_impl->cache.boundFbo == rt->fbo) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        m_impl->cache.boundFbo = 0;
    }

    // The color texture is managed as a separate TexHandle —
    // but we must NOT glDeleteTextures it via destroyTexture because
    // the FBO owns it. We delete it here and just remove the slot.
    //
    // [safety] If the user already called destroyTexture() on this handle
    // externally, the slot may be invalid or reused. Check validity first.
    if (rt->colorTexHandle.Valid() && m_impl->textures.isValid(rt->colorTexHandle.value)) {
        auto* glTex = m_impl->textures.get(rt->colorTexHandle.value);
        if (glTex && glTex->id != 0) {
            for (int i = 0; i < 8; ++i) {
                if (m_impl->cache.boundTextures[i] == glTex->id) {
                    m_impl->cache.boundTextures[i] = 0;
                }
            }
            glDeleteTextures(1, &glTex->id);
            glTex->id = 0;
        }
        rt->colorTex = 0;
        if (glTex && rt->depthTex != 0 && glTex->id == rt->depthTex) {
            rt->depthTex = 0;
        }
        uint8_t ng = m_impl->textures.remove(rt->colorTexHandle.value);
        if (ng > 0) m_impl->texAlloc.recycle(rt->colorTexHandle.Index(), ng);
        m_impl->stats.textureCount--;
    } else if (rt->colorTexHandle.Valid()) {
        // User destroyed the TexHandle externally — skip pool cleanup,
        // but still need to delete the raw GL object if not yet deleted.
        // We cannot know for sure, so only delete if colorTex != 0
        // and accept the risk of potential double-free if user also
        // manually deleted the GL id (which they shouldn't).
        if (rt->colorTex != 0) {
            glDeleteTextures(1, &rt->colorTex);
            rt->colorTex = 0;
        }
    }

    if (rt->fbo)      glDeleteFramebuffers(1, &rt->fbo);
    if (rt->colorTex) glDeleteTextures(1, &rt->colorTex);
    if (rt->depthRbo) glDeleteRenderbuffers(1, &rt->depthRbo);
    if (rt->depthTex) glDeleteTextures(1, &rt->depthTex);

    uint8_t newGen = m_impl->renderTargets.remove(h.value);
    if (newGen > 0) {
        m_impl->rtAlloc.recycle(h.Index(), newGen);
    }
    m_impl->stats.rtCount--;
}

bool GPUDevice::isRTValid(RTHandle h) const {
    return m_impl->renderTargets.isValid(h.value);
}

TexHandle GPUDevice::getRTColorTexture(RTHandle h) const {
    auto* rt = m_impl->renderTargets.get(h.value);
    if (!rt) return kNullTex;
    return rt->colorTexHandle;
}

std::pair<int, int> GPUDevice::getRTSize(RTHandle h) const {
    auto* rt = m_impl->renderTargets.get(h.value);
    if (!rt) return {0, 0};
    return {rt->width, rt->height};
}

// =========================================================================
//  State Management
// =========================================================================

void GPUDevice::applyState(const RenderState& state) {
    auto& c = m_impl->cache;

    // Blend
    if (state.blend != c.currentBlend) {
        if (state.blend == BlendMode::Disabled) {
            glDisable(GL_BLEND);
        } else {
            if (c.currentBlend == BlendMode::Disabled) {
                glEnable(GL_BLEND);
            }
            glBlendFunc(ToGlBlendSrc(state.blend), ToGlBlendDst(state.blend));
        }
        c.currentBlend = state.blend;
        m_impl->stats.stateChanges++;
    }

    // Cull face
    if (state.cull != c.currentCull) {
        if (state.cull == CullFace::None) {
            glDisable(GL_CULL_FACE);
        } else {
            if (c.currentCull == CullFace::None) {
                glEnable(GL_CULL_FACE);
            }
            glCullFace(ToGlCullFace(state.cull));
        }
        c.currentCull = state.cull;
        m_impl->stats.stateChanges++;
    }

    // Depth test
    if (state.depth_test != c.currentDepthTest) {
        if (state.depth_test) glEnable(GL_DEPTH_TEST);
        else                  glDisable(GL_DEPTH_TEST);
        c.currentDepthTest = state.depth_test;
        m_impl->stats.stateChanges++;
    }

    // Depth func
    if (state.depth_func != c.currentDepthFunc) {
        glDepthFunc(ToGlDepthFunc(state.depth_func));
        c.currentDepthFunc = state.depth_func;
        m_impl->stats.stateChanges++;
    }

    // Depth write
    if (state.depth_write != c.currentDepthWrite) {
        glDepthMask(state.depth_write ? GL_TRUE : GL_FALSE);
        c.currentDepthWrite = state.depth_write;
        m_impl->stats.stateChanges++;
    }

    // Color write
    if (state.color_write != c.currentColorWrite) {
        GLboolean v = state.color_write ? GL_TRUE : GL_FALSE;
        glColorMask(v, v, v, v);
        c.currentColorWrite = state.color_write;
        m_impl->stats.stateChanges++;
    }

    // Line width
    if (state.line_width != c.currentLineWidth) {
        glLineWidth(state.line_width);
        c.currentLineWidth = state.line_width;
        m_impl->stats.stateChanges++;
    }
}

void GPUDevice::bindShader(ShaderHandle h) {
    auto* shader = m_impl->shaders.get(h.value);
    if (!shader) return;
    m_impl->bindProgram(shader->program);
    m_impl->currentShader = h;
}

void GPUDevice::bindTexture(uint8_t unit, TexHandle h) {
    auto* tex = m_impl->textures.get(h.value);
    GLuint id = tex ? tex->id : 0;
    m_impl->bindTextureUnit(unit, id);
}

void GPUDevice::bindRT(RTHandle h) {
    if (!h.Valid()) {
        m_impl->bindFbo(0);
        return;
    }
    auto* rt = m_impl->renderTargets.get(h.value);
    if (!rt) {
        m_impl->bindFbo(0);
        return;
    }
    m_impl->bindFbo(rt->fbo);
}

void GPUDevice::setViewport(int x, int y, int w, int h) {
    auto& c = m_impl->cache;
    if (c.vpX == x && c.vpY == y && c.vpW == w && c.vpH == h) return;
    glViewport(x, y, w, h);
    c.vpX = x; c.vpY = y; c.vpW = w; c.vpH = h;
}

void GPUDevice::setScissor(int x, int y, int w, int h) {
    auto& c = m_impl->cache;
    if (w == 0 || h == 0) {
        if (c.scissorEnabled) {
            glDisable(GL_SCISSOR_TEST);
            c.scissorEnabled = false;
        }
        return;
    }
    if (!c.scissorEnabled) {
        glEnable(GL_SCISSOR_TEST);
        c.scissorEnabled = true;
    }
    if (c.scX != x || c.scY != y || c.scW != w || c.scH != h) {
        glScissor(x, y, w, h);
        c.scX = x; c.scY = y; c.scW = w; c.scH = h;
    }
}

void GPUDevice::clear(uint32_t flags, Color color, float depth, uint8_t stencil) {
    GLbitfield mask = 0;

    if (flags & kClearColor) {
        Vec4 c = ToVec4(color);
        glClearColor(c.r, c.g, c.b, c.a);
        mask |= GL_COLOR_BUFFER_BIT;

        // Temporarily enable color write if disabled
        if (!m_impl->cache.currentColorWrite) {
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        }
    }
    if (flags & kClearDepth) {
        glClearDepthf(depth);
        mask |= GL_DEPTH_BUFFER_BIT;

        // Temporarily enable depth write if disabled
        if (!m_impl->cache.currentDepthWrite) {
            glDepthMask(GL_TRUE);
        }
    }
    if (flags & kClearStencil) {
        glClearStencil(stencil);
        mask |= GL_STENCIL_BUFFER_BIT;
    }

    if (mask) glClear(mask);

    // Restore write masks
    if ((flags & kClearColor) && !m_impl->cache.currentColorWrite) {
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    }
    if ((flags & kClearDepth) && !m_impl->cache.currentDepthWrite) {
        glDepthMask(GL_FALSE);
    }
}

// =========================================================================
//  Uniform Upload
// =========================================================================

void GPUDevice::setUniform(uint16_t index, const UniformValue& value) {
    GLint loc = m_impl->getUniformLocation(index);
    if (loc < 0) return;

    switch (value.type) {
        case UniformType::Float:     glUniform1f(loc, value.data.f);        break;
        case UniformType::Vec2:      glUniform2fv(loc, 1, value.data.v2);   break;
        case UniformType::Vec3:      glUniform3fv(loc, 1, value.data.v3);   break;
        case UniformType::Vec4:      glUniform4fv(loc, 1, value.data.v4);   break;
        case UniformType::Int:
        case UniformType::Sampler2D: glUniform1i(loc, value.data.i);        break;
        case UniformType::IVec2:     glUniform2iv(loc, 1, value.data.iv2);  break;
        case UniformType::IVec3:     glUniform3iv(loc, 1, value.data.iv3);  break;
        case UniformType::IVec4:     glUniform4iv(loc, 1, value.data.iv4);  break;
        case UniformType::Mat3:
            glUniformMatrix3fv(loc, 1, GL_FALSE, value.data.m3);
            break;
        case UniformType::Mat4:
            glUniformMatrix4fv(loc, 1, GL_FALSE, value.data.m4);
            break;
        default: break;
    }
    m_impl->stats.uniformUploads++;
}

void GPUDevice::setUniform(uint16_t index, float v) {
    GLint loc = m_impl->getUniformLocation(index);
    if (loc >= 0) { glUniform1f(loc, v); m_impl->stats.uniformUploads++; }
}

void GPUDevice::setUniform(uint16_t index, const Vec4& v) {
    GLint loc = m_impl->getUniformLocation(index);
    if (loc >= 0) { glUniform4fv(loc, 1, glm::value_ptr(v)); m_impl->stats.uniformUploads++; }
}

void GPUDevice::setUniform(uint16_t index, const Mat4& m) {
    GLint loc = m_impl->getUniformLocation(index);
    if (loc >= 0) { glUniformMatrix4fv(loc, 1, GL_FALSE, glm::value_ptr(m)); m_impl->stats.uniformUploads++; }
}

void GPUDevice::setUniformMat4Array(uint16_t index, const Mat4* data, uint32_t count) {
    GLint loc = m_impl->getUniformLocation(index);
    if (loc >= 0 && data && count > 0) {
        glUniformMatrix4fv(loc, static_cast<GLsizei>(count), GL_FALSE,
                           reinterpret_cast<const float*>(data));
        m_impl->stats.uniformUploads++;
    }
}

void GPUDevice::setUniform(uint16_t index, const Mat3& m) {
    GLint loc = m_impl->getUniformLocation(index);
    if (loc >= 0) { glUniformMatrix3fv(loc, 1, GL_FALSE, glm::value_ptr(m)); m_impl->stats.uniformUploads++; }
}

void GPUDevice::setUniform(uint16_t index, int v) {
    GLint loc = m_impl->getUniformLocation(index);
    if (loc >= 0) { glUniform1i(loc, v); m_impl->stats.uniformUploads++; }
}

void GPUDevice::setUniform(uint16_t index, const Vec3& v) {
    GLint loc = m_impl->getUniformLocation(index);
    if (loc >= 0) { glUniform3fv(loc, 1, glm::value_ptr(v)); m_impl->stats.uniformUploads++; }
}

void GPUDevice::setUniform(uint16_t index, const Vec2& v) {
    GLint loc = m_impl->getUniformLocation(index);
    if (loc >= 0) { glUniform2fv(loc, 1, glm::value_ptr(v)); m_impl->stats.uniformUploads++; }
}

uint16_t GPUDevice::findUniform(const char* name) const {
    auto* shader = const_cast<Impl*>(m_impl.get())->getBoundShader();
    if (!shader || !name) return UINT16_MAX;
    for (size_t i = 0; i < shader->uniforms.size(); ++i) {
        if (shader->uniforms[i].name == name) {
            return static_cast<uint16_t>(i);
        }
    }
    return UINT16_MAX;
}

// =========================================================================
//  Draw Calls
// =========================================================================

void GPUDevice::draw(MeshHandle mesh, uint32_t offset, uint32_t count) {
    auto* m = m_impl->meshes.get(mesh.value);
    if (!m) return;

    m_impl->bindVao(m->vao);

    if (m->indexCount > 0) {
      // [修复] 绕过安卓/微信驱动的 VAO 状态丢失 Bug，强制重新绑定 IBO
      if (m->ibo) {
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m->ibo);
      }

        uint32_t drawCount = (count > 0) ? count : m->indexCount;
        GLenum indexType = m->is32bit ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
        size_t byteOffset = m->is32bit ? offset * 4 : offset * 2;

        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(drawCount),
                       indexType, reinterpret_cast<const void*>(byteOffset));

        m_impl->stats.triangles += drawCount / 3;
        m_impl->stats.vertices  += drawCount;
    } else {
        uint32_t drawCount = (count > 0) ? count : m->vertexCount;
        glDrawArrays(GL_TRIANGLES, static_cast<GLint>(offset),
                     static_cast<GLsizei>(drawCount));

        m_impl->stats.triangles += drawCount / 3;
        m_impl->stats.vertices  += drawCount;
    }

    m_impl->stats.drawCalls++;
}

void GPUDevice::drawSubMesh(MeshHandle mesh, uint32_t subMeshIndex) {
    auto* m = m_impl->meshes.get(mesh.value);
    if (!m || subMeshIndex >= m->subMeshes.size()) return;

    const auto& sm = m->subMeshes[subMeshIndex];

    // [fix] OpenGL ES 3.0 / WebGL2 does NOT support glDrawElementsBaseVertex
    // (that requires ES 3.2). If baseVertex != 0, the indices in the IBO
    // must have been pre-baked (offset added at load time) by ModelLoader.
    // We log a warning if baseVertex is non-zero as a safety net — it means
    // the loader forgot to bake, and rendering will be corrupted.
    if (sm.baseVertex != 0) {
        Log(LogLvl::Warn, "[GPUDevice] drawSubMesh: baseVertex=%u is non-zero. "
            "ES 3.0 does not support glDrawElementsBaseVertex. "
            "Indices must be pre-baked by the loader.", sm.baseVertex);
    }

    draw(mesh, sm.indexOffset, sm.indexCount);
}

void GPUDevice::drawInstanced(MeshHandle mesh, uint32_t instances,
                               uint32_t offset, uint32_t count,
                               GLuint instanceVBO, uint32_t instanceDataOffset,
                               const VertexLayout& instanceLayout) {
    auto* m = m_impl->meshes.get(mesh.value);
    if (!m || instances == 0) return;

    m_impl->bindVao(m->vao);

    // Bind global instance VBO and configure instance attributes
    if (instanceVBO != 0) {
        glBindBuffer(GL_ARRAY_BUFFER, instanceVBO);

        uint32_t stride = instanceLayout.stride(1);
        if (stride == 0) {
            stride = sizeof(InstanceData3D);
        }

        // Calculate base offset in bytes
        size_t baseOffset = static_cast<size_t>(instanceDataOffset) * sizeof(InstanceData3D);

        uint32_t attrCount = instanceLayout.attributeCount();
        const VertexAttr* attrs = instanceLayout.attributes();
        for (uint32_t i = 0; i < attrCount; ++i) {
            const VertexAttr& attr = attrs[i];
            if (attr.slot != 1) continue;

            GLuint loc = GetLocationForSemantic(attr.semantic);
            auto params = ToGlAttrParams(attr.type);

            // Calculate pointer with offset
            const void* ptr = reinterpret_cast<const void*>(
                baseOffset + static_cast<uintptr_t>(attr.offset));

            glEnableVertexAttribArray(loc);
            if (params.isInteger) {
                glVertexAttribIPointer(loc, params.components, params.type,
                                       static_cast<GLsizei>(stride), ptr);
            } else {
                glVertexAttribPointer(loc, params.components, params.type,
                                      params.normalized,
                                      static_cast<GLsizei>(stride), ptr);
            }
            glVertexAttribDivisor(loc, 1);
        }
    }

    if (m->indexCount > 0) {
        // [修复] 绕过安卓/微信驱动的 VAO 状态丢失 Bug，强制重新绑定 IBO
        if (m->ibo) {
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m->ibo);
        }

        uint32_t drawCount = (count > 0) ? count : m->indexCount;
        GLenum indexType = m->is32bit ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
        size_t byteOffset = m->is32bit ? offset * 4 : offset * 2;

        glDrawElementsInstanced(GL_TRIANGLES, static_cast<GLsizei>(drawCount),
                                indexType,
                                reinterpret_cast<const void*>(byteOffset),
                                static_cast<GLsizei>(instances));

        m_impl->stats.triangles += (drawCount / 3) * instances;
        m_impl->stats.vertices  += drawCount * instances;
    } else {
        uint32_t drawCount = (count > 0) ? count : m->vertexCount;
        glDrawArraysInstanced(GL_TRIANGLES, static_cast<GLint>(offset),
                              static_cast<GLsizei>(drawCount),
                              static_cast<GLsizei>(instances));

        m_impl->stats.triangles += (drawCount / 3) * instances;
        m_impl->stats.vertices  += drawCount * instances;
    }

    m_impl->stats.drawCalls++;
}

// =========================================================================
//  Statistics
// =========================================================================

const FrameStats& GPUDevice::stats() const { return m_impl->stats; }

void GPUDevice::resetStats() {
    // Preserve resource counts
    uint32_t mc = m_impl->stats.meshCount;
    uint32_t tc = m_impl->stats.textureCount;
    uint32_t sc = m_impl->stats.shaderCount;
    uint32_t rc = m_impl->stats.rtCount;
    m_impl->stats = FrameStats{};
    m_impl->stats.meshCount    = mc;
    m_impl->stats.textureCount = tc;
    m_impl->stats.shaderCount  = sc;
    m_impl->stats.rtCount      = rc;
}

uint32_t GPUDevice::meshCount() const    { return m_impl->stats.meshCount; }
uint32_t GPUDevice::textureCount() const { return m_impl->stats.textureCount; }
uint32_t GPUDevice::shaderCount() const  { return m_impl->stats.shaderCount; }
uint32_t GPUDevice::rtCount() const      { return m_impl->stats.rtCount; }

// =========================================================================
//  Built-in Resources
// =========================================================================

TexHandle GPUDevice::getWhiteTexture() {
    if (!m_impl->whiteTex.Valid()) {
        m_impl->whiteTex = m_impl->createSolidColorTexture(255, 255, 255, 255);
    }
    return m_impl->whiteTex;
}

TexHandle GPUDevice::getNormalTexture() {
    if (!m_impl->normalTex.Valid()) {
        m_impl->normalTex = m_impl->createSolidColorTexture(128, 128, 255, 255);
    }
    return m_impl->normalTex;
}

uint32_t GPUDevice::getDummyVAO() const { return m_impl->dummyVao; }

void GPUDevice::drawFullscreenTriangle() {
    m_impl->bindVao(m_impl->dummyVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    m_impl->stats.triangles += 1;
    m_impl->stats.vertices  += 3;
}

// =========================================================================
//  UBO (Uniform Buffer Object) management
// =========================================================================

UBOHandle GPUDevice::createUBO(uint32_t sizeBytes) {
    // WebGL 2.0 GL_MAX_UNIFORM_BLOCK_SIZE minimum = 16384 bytes (16KB).
    // Some mobile GPUs may have smaller limits. Reject oversized UBOs early.
    if (sizeBytes == 0 || sizeBytes > 16384) {
        Log(LogLvl::Error, "[GPUDevice] createUBO: size %u is invalid (must be 1..16384)", sizeBytes);
        return kNullUBO;
    }

    auto handle = m_impl->uboAlloc.allocate();
    GlUBO ubo;
    ubo.sizeBytes = sizeBytes;

    glGenBuffers(1, &ubo.bufferId);
    glBindBuffer(GL_UNIFORM_BUFFER, ubo.bufferId);
    glBufferData(GL_UNIFORM_BUFFER, sizeBytes, nullptr, GL_DYNAMIC_DRAW);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);

    m_impl->ubos.insertAt(handle.value, std::move(ubo));
    return handle;
}

void GPUDevice::destroyUBO(UBOHandle h) {
    if (!h.Valid()) return;
    GlUBO* ubo = m_impl->ubos.get(h.value);
    if (!ubo) return;
    glDeleteBuffers(1, &ubo->bufferId);
    ubo->bufferId = 0;
    m_impl->ubos.remove(h.value);
    m_impl->uboAlloc.recycle(h.Index(), h.Generation());
}

void GPUDevice::bindUBO(UBOHandle h, uint8_t bindingPoint) {
    GlUBO* ubo = m_impl->ubos.get(h.value);
    if (!ubo || !ubo->bufferId) return;
    glBindBufferBase(GL_UNIFORM_BUFFER, bindingPoint, ubo->bufferId);
}

void GPUDevice::updateUBO(UBOHandle h, uint32_t offset, const void* data, uint32_t size) {
    GlUBO* ubo = m_impl->ubos.get(h.value);
    if (!ubo || !ubo->bufferId || !data || size == 0) return;
    if (offset + size > ubo->sizeBytes) {
        Log(LogLvl::Error, "[GPUDevice] UBO update out of bounds: offset=%u + size=%u > %u",
            offset, size, ubo->sizeBytes);
        return;
    }
    glBindBuffer(GL_UNIFORM_BUFFER, ubo->bufferId);
    glBufferSubData(GL_UNIFORM_BUFFER, offset, size, data);
}

// =========================================================================
//  Transform Feedback (for GPU particle systems)
// =========================================================================

uint32_t GPUDevice::createTransformFeedback() {
    GLuint tf = 0;
    glGenTransformFeedbacks(1, &tf);
    if (tf == 0) {
        Log(LogLvl::Error, "[GPUDevice] Failed to create Transform Feedback object");
        return 0;
    }
    return static_cast<uint32_t>(tf);
}

void GPUDevice::destroyTransformFeedback(uint32_t tf) {
    if (tf == 0) return;
    glDeleteTransformFeedbacks(1, &tf);
}

void GPUDevice::bindTransformFeedback(uint32_t tf) {
    glBindTransformFeedback(GL_TRANSFORM_FEEDBACK, tf);
}

void GPUDevice::unbindTransformFeedback() {
    glBindTransformFeedback(GL_TRANSFORM_FEEDBACK, 0);
}

void GPUDevice::beginTransformFeedback(uint32_t primitiveMode) {
    glBeginTransformFeedback(primitiveMode);
}

void GPUDevice::endTransformFeedback() {
    glEndTransformFeedback();
}

void GPUDevice::setRasterizerDiscard(bool discard) {
    if (discard) {
        glEnable(GL_RASTERIZER_DISCARD);
    } else {
        glDisable(GL_RASTERIZER_DISCARD);
    }
}

uint32_t GPUDevice::createTFVBO(uint32_t sizeBytes, const void* initialData) {
    if (sizeBytes == 0) {
        Log(LogLvl::Error, "[GPUDevice] createTFVBO: size cannot be 0");
        return 0;
    }

    GLuint vbo = 0;
    glGenBuffers(1, &vbo);
    if (vbo == 0) {
        Log(LogLvl::Error, "[GPUDevice] Failed to create TF VBO");
        return 0;
    }

    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeBytes, initialData, GL_DYNAMIC_COPY);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    return static_cast<uint32_t>(vbo);
}

void GPUDevice::destroyTFVBO(uint32_t vbo) {
    if (vbo == 0) return;
    GLuint v = static_cast<GLuint>(vbo);
    glDeleteBuffers(1, &v);
}

void GPUDevice::bindTFBuffer(uint32_t vbo, uint32_t index) {
    glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, index, vbo);
}

void GPUDevice::drawPoints(uint32_t count) {
    glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(count));
    m_impl->stats.vertices += count;
    m_impl->stats.drawCalls++;
}

void GPUDevice::drawParticlesInstanced(uint32_t quadVAO, uint32_t particleVBO,
                                        uint32_t particleCount, uint32_t particleStride) {
    m_impl->bindVao(quadVAO);

    glBindBuffer(GL_ARRAY_BUFFER, particleVBO);

    // Location 0 (a_quadPos) is already stored in the VAO from createVAOs().
    // Locations 1-4 are per-instance particle data from the ping-pong VBO.
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, particleStride, (void*)0);
    glVertexAttribDivisor(1, 1);

    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, particleStride, (void*)16);
    glVertexAttribDivisor(2, 1);

    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, particleStride, (void*)32);
    glVertexAttribDivisor(3, 1);

    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, particleStride, (void*)48);
    glVertexAttribDivisor(4, 1);

    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(particleCount));

    m_impl->stats.triangles += 2 * particleCount;
    m_impl->stats.vertices  += 4 * particleCount;
    m_impl->stats.drawCalls++;

    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

// =========================================================================
//  Debug
// =========================================================================

void GPUDevice::printDebugInfo() const {
    Log(LogLvl::Info, "[GPUDevice] Resources: %u meshes, %u textures, %u shaders, %u RTs",
        m_impl->stats.meshCount, m_impl->stats.textureCount,
        m_impl->stats.shaderCount, m_impl->stats.rtCount);
    Log(LogLvl::Info, "[GPUDevice] Frame: %u draws, %u tris, %u state changes",
        m_impl->stats.drawCalls, m_impl->stats.triangles,
        m_impl->stats.stateChanges);
}

// =========================================================================
//  Shared GLSL chunk strings
//
//  Each chunk is a GLSL snippet inserted into factory-assembled sources.
//  Naming conventions for the implicit interface:
//    Inputs:  N (vec3 normalized world normal), albedo (vec4 base color),
//             v_worldPos (vec3, for specular), v_uv (vec2, for normal map),
//             v_tangent / v_normal (for kNormalMapApplyV2)
//    Outputs: fragColor (vec4); N is overwritten by kNormalMapApplyV2
//  Local names are prefixed with underscore to avoid shadowing.
// =========================================================================

} // namespace spt3d