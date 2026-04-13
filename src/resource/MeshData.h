#pragma once

#include "../Handle.h"
#include "../Types.h"
#include "../render/VertexBuffer.h"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace spt3d {
    struct SubMesh {
        uint32_t indexOffset = 0;
        uint32_t indexCount = 0;
        uint32_t baseVertex = 0;
        uint32_t materialIdx = 0;
        AABB bounds;
    };

    struct MeshFileHeader {
        uint32_t magic = 0x48534D53;
        uint32_t version = 2;
        uint32_t vertexCount = 0;
        uint32_t indexCount = 0;
        uint32_t submeshCount = 0;
        uint32_t boneCount = 0;
        uint32_t use32bitIndices = 0;
        uint32_t attrCount = 0;
        uint32_t flags = 0;
        float boundsMin[3] = {0, 0, 0};
        float boundsMax[3] = {0, 0, 0};
        uint32_t nameLength = 0;
    };

    struct MeshData {
        VertexBuffer vertices;
        IndexBuffer indices;
        std::vector<SubMesh> submeshes;

        AABB bounds;

        SkeletonHandle skeleton;
        std::vector<Mat4> inverseBindPoses;

        std::string name;
        uint32_t flags = 0;

        bool isSkinned() const { return !inverseBindPoses.empty(); }

        uint32_t vertexCount() const { return vertices.vertexCount(); }

        uint32_t indexCount() const { return indices.indexCount(); }

        uint32_t subMeshCount() const { return static_cast<uint32_t>(submeshes.size()); }

        bool isIndexed() const { return indexCount() > 0; }

        const void *vertexData() const { return vertices.data(0); }

        const void *indexData() const { return indices.data(); }

        size_t vertexBytes() const { return vertices.totalByteSize(); }

        size_t indexBytes() const { return indices.byteSize(); }

        uint32_t stride() const { return vertices.layout().stride(0); }

        void calculateBounds();

        void calculateNormals();

        void calculateTangents();

        void serialize(std::vector<uint8_t> &out) const;

        static bool deserialize(const uint8_t *data, size_t size, MeshData &out);

        static MeshData merge(const std::vector<MeshData> &meshes);
    };

    class MeshBuilder {
    public:
        MeshBuilder();

        ~MeshBuilder();

        MeshBuilder(MeshBuilder &&) noexcept;

        MeshBuilder &operator=(MeshBuilder &&) noexcept;

        MeshBuilder(const MeshBuilder &) = delete;

        MeshBuilder &operator=(const MeshBuilder &) = delete;

        MeshBuilder &setLayout(const VertexLayout &layout);

        MeshBuilder &useStaticMeshLayout();

        MeshBuilder &useSkinnedMeshLayout();

        MeshBuilder &reserve(uint32_t vertexCount, uint32_t indexCount = 0);

        MeshBuilder &positions(const Vec3 *data, uint32_t count);

        MeshBuilder &normals(const Vec3 *data, uint32_t count);

        MeshBuilder &tangents(const Vec4 *data, uint32_t count);

        MeshBuilder &bitangents(const Vec3 *data, uint32_t count);

        MeshBuilder &uvs(uint8_t index, const Vec2 *data, uint32_t count);

        MeshBuilder &colors(uint8_t index, const Vec4 *data, uint32_t count);

        MeshBuilder &joints(uint8_t index, const uint8_t *data, uint32_t count);

        MeshBuilder &joints(uint8_t index, const uint16_t *data, uint32_t count);

        MeshBuilder &weights(uint8_t index, const Vec4 *data, uint32_t count);

        MeshBuilder &uv0(const Vec2 *data, uint32_t count) { return uvs(0, data, count); }

        MeshBuilder &uv1(const Vec2 *data, uint32_t count) { return uvs(1, data, count); }

        MeshBuilder &color(const Vec4 *data, uint32_t count) { return colors(0, data, count); }

        MeshBuilder &indices(const uint16_t *data, uint32_t count);

        MeshBuilder &indices(const uint32_t *data, uint32_t count);

        MeshBuilder &addSubMesh(uint32_t indexOffset, uint32_t indexCount, uint32_t baseVertex = 0,
                                uint32_t materialIdx = 0);

        MeshBuilder &setSkeleton(SkeletonHandle skeleton);

        MeshBuilder &setInverseBindPoses(const Mat4 *data, uint32_t count);

        MeshBuilder &setName(const std::string &name);

        MeshBuilder &setFlags(uint32_t flags);

        MeshData build();

        void reset();

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };

    MeshData GenPlaneData(float w, float h, int sx = 1, int sz = 1);

    MeshData GenCubeData(float w, float h, float d);

    MeshData GenSphereData(float r, int rings = 16, int slices = 16);

    MeshData GenHemiSphereData(float r, int rings = 16, int slices = 16);

    MeshData GenCylinderData(float r, float h, int slices = 16);

    MeshData GenConeData(float r, float h, int slices = 16);

    MeshData GenTorusData(float r, float tube, int rseg = 24, int tseg = 12);

    MeshData GenCapsuleData(float r, float h, int rings = 8, int slices = 16);

    MeshData GenFullscreenTriData();

    MeshData GenTriangleData(float size);
} // namespace spt3d
