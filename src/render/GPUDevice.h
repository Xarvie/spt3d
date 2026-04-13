// spt3d/src/render/GPUDevice.h — OpenGL ES 3.0 resource manager + draw dispatcher
// [THREAD: main] — Single-threaded access, no synchronization needed.
//
// Design overview:
//   GPUDevice owns all GPU-side objects (meshes, textures, shaders, render
//   targets) and exposes them exclusively through typed Handles. It wraps
//   every OpenGL ES 3.0 / WebGL2 call so that no raw GL leaks into the
//   rest of the engine.
//
//   Internally it maintains:
//     - One SlotMap<GlXxx> per resource type, keyed by the public Handle
//     - A GL state cache that tracks currently bound program, textures,
//       VAO, FBO, blend/depth/cull state — and skips redundant GL calls
//     - Uniform upload helpers that batch glUniform* calls
//
//   Resource lifecycle:
//     1. User calls create*(desc/data) → gets a Handle back immediately
//     2. GPUDevice allocates GL objects, fills the slot map
//     3. User passes Handle to draw calls or Material
//     4. User calls destroy*(handle) → GL objects deleted, slot recycled
//     5. Stale handles (wrong generation) silently resolve to nullptr
//
//   This file is the public header. The .cpp contains all GL includes
//   and implementation details — nothing in this header references GL types.
//
// Memory policy:
//   GPUDevice does NOT own CPU-side data (MeshData, TextureData, etc.).
//   After a GPU resource is created, the caller may release CPU data.
//   Dynamic meshes retain a CPU shadow only if explicitly requested.
//
// Error handling:
//   Creation functions return kNullXxx on failure and log the error.
//   The caller must check handle validity before use.
//   In debug builds, GPUDevice inserts glGetError checks after each
//   state-changing call.
#pragma once

#include "../Handle.h"
#include "../Types.h"
#include "../RenderEnums.h"
#include "ShaderDesc.h"
#include "VertexLayout.h"
#include "UBOLayouts.h"

#include <cstdint>
#include <memory>

namespace spt3d {

struct MeshData;
struct TextureData;

// =========================================================================
//  Frame statistics
// =========================================================================

struct FrameStats {
    uint32_t drawCalls       = 0;
    uint32_t triangles       = 0;
    uint32_t vertices        = 0;
    uint32_t stateChanges    = 0;   // blend + depth + cull transitions
    uint32_t shaderBinds     = 0;
    uint32_t textureBinds    = 0;
    uint32_t vaoBinds        = 0;
    uint32_t fboBinds        = 0;
    uint32_t uniformUploads  = 0;
    uint32_t meshCount       = 0;   // live GPU meshes
    uint32_t textureCount    = 0;   // live GPU textures
    uint32_t shaderCount     = 0;   // live GPU shaders
    uint32_t rtCount         = 0;   // live render targets
};

// =========================================================================
//  Uniform value — type-safe union for setting uniforms
// =========================================================================

struct UniformValue {
    UniformType type = UniformType::Float;

    union {
        float    f;
        int32_t  i;
        float    v2[2];
        float    v3[3];
        float    v4[4];
        int32_t  iv2[2];
        int32_t  iv3[3];
        int32_t  iv4[4];
        float    m3[9];
        float    m4[16];
    } data{};

    static UniformValue Float(float v);
    static UniformValue Vec2(float x, float y);
    static UniformValue Vec3(float x, float y, float z);
    static UniformValue Vec3(spt3d::Vec3 v);
    static UniformValue Vec4(float x, float y, float z, float w);
    static UniformValue Vec4(spt3d::Vec4 v);
    static UniformValue Vec4(Color c);
    static UniformValue Int(int v);
    static UniformValue Mat3(const spt3d::Mat3& m);
    static UniformValue Mat4(const spt3d::Mat4& m);
    static UniformValue Sampler(int unit);
};

// =========================================================================
//  GPUDevice
// =========================================================================

class GPUDevice {
public:
    GPUDevice();
    ~GPUDevice();

    GPUDevice(const GPUDevice&) = delete;
    GPUDevice& operator=(const GPUDevice&) = delete;

    // -----------------------------------------------------------------
    //  Lifecycle
    // -----------------------------------------------------------------

    /// Initialize the device. Must be called after a valid GL context exists.
    /// Returns false if the GL context is insufficient (< ES 3.0).
    bool init();

    /// Release all GPU resources and reset internal state.
    /// Safe to call multiple times.
    void shutdown();

    // -----------------------------------------------------------------
    //  Mesh resources
    // -----------------------------------------------------------------

    /// Create a static GPU mesh from MeshData (copies vertex + index data).
    /// The MeshData can be released after this call.
    MeshHandle createMesh(const MeshData& data);

    /// Create a dynamic mesh with pre-allocated buffer capacity.
    /// Suitable for batched 2D/VG geometry that changes every frame.
    /// @param layout  Vertex attribute layout
    /// @param maxVertices  Maximum vertex count (buffer is pre-allocated)
    /// @param maxIndices   Maximum index count (0 = non-indexed)
    /// @param use32bitIdx  true = 32-bit indices, false = 16-bit
    MeshHandle createDynamicMesh(const VertexLayout& layout,
                                 uint32_t maxVertices,
                                 uint32_t maxIndices = 0,
                                 bool use32bitIdx = false);

    /// Update a dynamic mesh's vertex and/or index data.
    /// Only valid for meshes created with createDynamicMesh().
    /// @param h           Handle to the dynamic mesh
    /// @param vertexData  Pointer to vertex data (interleaved, slot 0)
    /// @param vertexCount Number of vertices to upload
    /// @param indexData   Pointer to index data (null = don't update)
    /// @param indexCount  Number of indices to upload
    void updateDynamicMesh(MeshHandle h,
                           const void* vertexData, uint32_t vertexCount,
                           const void* indexData = nullptr, uint32_t indexCount = 0);

    /// Destroy a mesh and free its GPU buffers.
    void destroyMesh(MeshHandle h);

    /// Query whether a mesh handle is still valid.
    bool isMeshValid(MeshHandle h) const;

    // -----------------------------------------------------------------
    //  Texture resources
    // -----------------------------------------------------------------

    /// Create a texture from a descriptor (flexible: specify format, size, etc.).
    TexHandle createTexture(const TexDesc& desc);

    /// Create a texture directly from TextureData (convenience).
    TexHandle createTexture(const TextureData& data);

    /// Update a sub-region of an existing texture.
    /// @param h      Texture handle
    /// @param x, y   Offset in pixels
    /// @param w, hh  Region size in pixels
    /// @param pixels  Pixel data (must match the texture's format)
    /// @param regenerateMips  If true AND texture has mips, regenerate them.
    ///                        Default false — caller controls mip updates.
    ///                        Set to true only for infrequent full-texture
    ///                        updates. For video/dynamic text, leave false.
    void updateTexture(TexHandle h, int x, int y, int w, int hh,
                       const void* pixels, bool regenerateMips = false);

    /// Destroy a texture and free GPU memory.
    void destroyTexture(TexHandle h);

    /// Query whether a texture handle is still valid.
    bool isTextureValid(TexHandle h) const;

    // -----------------------------------------------------------------
    //  Shader resources
    // -----------------------------------------------------------------

    /// Create a shader program from a ShaderDesc.
    /// Compiles vertex + fragment shaders, links the program, and queries
    /// all uniform locations declared in desc.uniforms.
    /// Returns kNullShader on compile/link failure (error is logged).
    ShaderHandle createShader(const ShaderDesc& desc);

    /// Destroy a shader program.
    void destroyShader(ShaderHandle h);

    /// Query whether a shader handle is still valid.
    bool isShaderValid(ShaderHandle h) const;

    // -----------------------------------------------------------------
    //  Render target resources
    // -----------------------------------------------------------------

    /// Create an off-screen render target (FBO + color/depth attachments).
    RTHandle createRT(const RTDesc& desc);

    /// Resize an existing render target (re-creates attachments).
    void resizeRT(RTHandle h, int width, int height);

    /// Destroy a render target and its attachments.
    void destroyRT(RTHandle h);

    /// Query whether a render target handle is still valid.
    bool isRTValid(RTHandle h) const;

    /// Get the color texture of a render target (for sampling in a later pass).
    TexHandle getRTColorTexture(RTHandle h) const;

    /// Get the dimensions of a render target. Returns (0,0) if invalid.
    std::pair<int, int> getRTSize(RTHandle h) const;

    // -----------------------------------------------------------------
    //  State management (cached — redundant calls are skipped)
    // -----------------------------------------------------------------

    /// Apply a complete RenderState (blend, cull, depth).
    void applyState(const RenderState& state);

    /// Bind a shader program. Subsequent uniform uploads target this program.
    void bindShader(ShaderHandle h);

    /// Bind a texture to a specific texture unit (0–7).
    void bindTexture(uint8_t unit, TexHandle h);

    /// Bind a render target as the current draw target.
    /// Pass kNullRT to bind the default framebuffer (screen).
    void bindRT(RTHandle h);

    /// Set the viewport (in pixels).
    void setViewport(int x, int y, int w, int h);

    /// Set the scissor rect (in pixels). Pass w=0 to disable scissor.
    void setScissor(int x, int y, int w, int h);

    /// Clear the current render target.
    void clear(uint32_t flags, Color color = Colors::Black,
               float depth = 1.0f, uint8_t stencil = 0);

    static constexpr uint32_t kClearColor   = 0x01;
    static constexpr uint32_t kClearDepth   = 0x02;
    static constexpr uint32_t kClearStencil = 0x04;

    // -----------------------------------------------------------------
    //  Uniform upload
    //
    //  Uniforms are identified by index into the ShaderDesc::uniforms
    //  array that was used to create the currently bound shader.
    //  This avoids string lookups at draw time.
    // -----------------------------------------------------------------

    /// Set a single uniform by declaration index.
    void setUniform(uint16_t index, const UniformValue& value);

    /// Set a uniform float.
    void setUniform(uint16_t index, float v);

    /// Set a uniform vec4.
    void setUniform(uint16_t index, const Vec4& v);

    /// Set a uniform mat4.
    void setUniform(uint16_t index, const Mat4& m);

    /// Set a uniform mat4 array (e.g. bone palette).
    void setUniformMat4Array(uint16_t index, const Mat4* data, uint32_t count);

    /// Set a uniform mat3.
    void setUniform(uint16_t index, const Mat3& m);

    /// Set a uniform int (also used for sampler unit binding).
    void setUniform(uint16_t index, int v);

    /// Set a uniform vec3.
    void setUniform(uint16_t index, const Vec3& v);

    /// Set a uniform vec2.
    void setUniform(uint16_t index, const Vec2& v);

    /// Look up a uniform index by name in the currently bound shader.
    /// Returns UINT16_MAX if not found. Prefer index-based access.
    uint16_t findUniform(const char* name) const;

    // -----------------------------------------------------------------
    //  Draw calls
    // -----------------------------------------------------------------

    /// Bind a mesh's VAO (cached) and issue a draw call.
    /// @param mesh   Handle to a mesh
    /// @param offset Index offset (in elements, not bytes)
    /// @param count  Number of indices (or vertices if non-indexed) to draw
    void draw(MeshHandle mesh, uint32_t offset = 0, uint32_t count = 0);

    /// Draw a specific sub-mesh.
    void drawSubMesh(MeshHandle mesh, uint32_t subMeshIndex);

    /// Draw instanced (for particle systems, grass, etc.).
    /// @param mesh              Target mesh handle
    /// @param instances         Number of instances to draw
    /// @param offset            Index offset (in elements, not bytes)
    /// @param count             Number of indices/vertices to draw (0 = all)
    /// @param instanceVBO       Global instance VBO containing instance data
    /// @param instanceDataOffset Offset in InstanceData3D elements (not bytes)
    /// @param instanceLayout    Layout describing per-instance attributes
    void drawInstanced(MeshHandle mesh, uint32_t instances,
                       uint32_t offset, uint32_t count,
                       uint32_t instanceVBO, uint32_t instanceDataOffset,
                       const VertexLayout& instanceLayout);

    // -----------------------------------------------------------------
    //  Uniform Buffer Object (UBO) management — for Uber Shader system
    //
    //  UBOs allow batch-uploading many uniforms in a single
    //  glBufferSubData call, reducing CPU→GPU sync overhead.
    // -----------------------------------------------------------------

    /// Create a UBO with the given byte size (GL_DYNAMIC_DRAW).
    /// Returns kNullUBO on failure.
    UBOHandle createUBO(uint32_t sizeBytes);

    /// Destroy a UBO and free its GPU buffer.
    void destroyUBO(UBOHandle h);

    /// Bind a UBO to a specific binding point (0–3).
    void bindUBO(UBOHandle h, uint8_t bindingPoint);

    /// Upload data to a UBO region (glBufferSubData).
    /// @param h       UBO handle
    /// @param offset  Byte offset within the buffer
    /// @param data    Source data pointer
    /// @param size    Number of bytes to upload
    void updateUBO(UBOHandle h, uint32_t offset, const void* data, uint32_t size);



    // -----------------------------------------------------------------
    //  Transform Feedback (for GPU particle systems)
    //
    //  Transform Feedback allows capturing vertex shader outputs into
    //  a VBO, enabling GPU-only particle simulation without CPU roundtrip.
    //  Fully supported in WebGL2 / GLES 3.0.
    // -----------------------------------------------------------------

    /// Create a Transform Feedback object.
    /// Returns a GL TF object ID (0 on failure).
    uint32_t createTransformFeedback();

    /// Destroy a Transform Feedback object.
    void destroyTransformFeedback(uint32_t tf);

    /// Bind a Transform Feedback object for capture.
    void bindTransformFeedback(uint32_t tf);

    /// Unbind any Transform Feedback object.
    void unbindTransformFeedback();

    /// Begin Transform Feedback capture.
    /// @param primitiveMode GL_POINTS, GL_LINES, or GL_TRIANGLES
    void beginTransformFeedback(uint32_t primitiveMode);

    /// End Transform Feedback capture.
    void endTransformFeedback();

    /// Enable/disable rasterizer discard.
    /// When enabled, fragment shader is not executed (for TF-only passes).
    void setRasterizerDiscard(bool discard);

    /// Create a VBO suitable for Transform Feedback output.
    /// @param sizeBytes Buffer size in bytes
    /// @param initialData Optional initial data (can be nullptr)
    /// @return VBO ID (0 on failure)
    uint32_t createTFVBO(uint32_t sizeBytes, const void* initialData = nullptr);

    /// Destroy a TF VBO.
    void destroyTFVBO(uint32_t vbo);

    /// Bind a VBO to Transform Feedback output.
    /// @param vbo VBO ID
    /// @param index TF binding index (usually 0)
    void bindTFBuffer(uint32_t vbo, uint32_t index = 0);

    /// Draw points for Transform Feedback capture.
    /// Used in particle update passes.
    void drawPoints(uint32_t count);

    /// Draw instanced billboards for particle rendering.
    /// @param quadVAO VAO with 4-vertex quad
    /// @param particleVBO VBO containing per-particle instance data
    /// @param particleCount Number of particles (instances)
    /// @param particleStride Stride of particle data in bytes
    void drawParticlesInstanced(uint32_t quadVAO, uint32_t particleVBO,
                                uint32_t particleCount, uint32_t particleStride);

    // -----------------------------------------------------------------
    //  Statistics
    // -----------------------------------------------------------------

    /// Get frame statistics (draw calls, triangles, state changes, etc.).
    const FrameStats& stats() const;

    /// Reset per-frame counters. Call at the start of each frame.
    void resetStats();

    // -----------------------------------------------------------------
    //  Resource counts (for debugging / memory tracking)
    // -----------------------------------------------------------------

    uint32_t meshCount() const;
    uint32_t textureCount() const;
    uint32_t shaderCount() const;
    uint32_t rtCount() const;

    // -----------------------------------------------------------------
    //  Built-in resources
    // -----------------------------------------------------------------



    /// Get a 1×1 white texture (for untextured materials).
    TexHandle getWhiteTexture();

    /// Get a 1×1 flat-normal texture (128,128,255).
    TexHandle getNormalTexture();

    /// Get the dummy VAO for fullscreen draws.
    /// (Internal — exposed for Renderer, not for end users.)
    uint32_t getDummyVAO() const;

    /// Draw a fullscreen triangle (3 vertices, no index buffer).
    /// Uses the internal dummy VAO (WebGL2 requires a bound VAO).
    /// Designed for PostFX blit passes where vertex data is generated in VS.
    void drawFullscreenTriangle();

    // -----------------------------------------------------------------
    //  Debug
    // -----------------------------------------------------------------

    /// Print all live resources to the log.
    void printDebugInfo() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace spt3d