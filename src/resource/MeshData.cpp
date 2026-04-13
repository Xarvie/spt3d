// spt3d/resource/MeshData.cpp

#include "MeshData.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <iostream>

namespace spt3d {
    static constexpr float PI = 3.14159265358979323846f;

    struct MeshBuilder::Impl {
        VertexLayout layout;
        VertexBuffer vertices;
        IndexBuffer indices;
        std::vector<SubMesh> submeshes;
        std::vector<Mat4> inverseBindPoses;
        SkeletonHandle skeleton;
        std::string name;
        uint32_t flags = 0;
        bool layoutSet = false;

        std::vector<Vec3> posTemp;
        std::vector<Vec3> normTemp;
        std::vector<Vec2> uv0Temp;
        std::vector<Vec2> uv1Temp;
        std::vector<Vec4> tanTemp;
        std::vector<Vec4> colorTemp;
        std::vector<uint8_t> jointTemp;
        std::vector<Vec4> weightTemp;
        uint32_t vertexCount = 0;
        bool use32bitIndices = false;
    };

    MeshBuilder::MeshBuilder() : m_impl(std::make_unique<Impl>()) {
    }

    MeshBuilder::~MeshBuilder() = default;

    MeshBuilder::MeshBuilder(MeshBuilder &&) noexcept = default;

    MeshBuilder &MeshBuilder::operator=(MeshBuilder &&) noexcept = default;

    MeshBuilder &MeshBuilder::setLayout(const VertexLayout &layout) {
        m_impl->layout = layout;
        m_impl->layoutSet = true;
        return *this;
    }

    MeshBuilder &MeshBuilder::useStaticMeshLayout() { return setLayout(VertexLayout::StaticMesh()); }

    MeshBuilder &MeshBuilder::useSkinnedMeshLayout() { return setLayout(VertexLayout::SkinnedMesh()); }

    MeshBuilder &MeshBuilder::reserve(uint32_t vertexCount, uint32_t indexCount) {
        m_impl->vertexCount = vertexCount;
        m_impl->posTemp.reserve(vertexCount);
        m_impl->normTemp.reserve(vertexCount);
        m_impl->uv0Temp.reserve(vertexCount);
        m_impl->tanTemp.reserve(vertexCount);
        m_impl->colorTemp.reserve(vertexCount);
        if (indexCount > 0 && vertexCount > 65535) {
            m_impl->use32bitIndices = true;
        }
        return *this;
    }

    MeshBuilder &MeshBuilder::positions(const Vec3 *data, uint32_t count) {
        m_impl->posTemp.assign(data, data + count);
        m_impl->vertexCount = count;
        return *this;
    }

    MeshBuilder &MeshBuilder::normals(const Vec3 *data, uint32_t count) {
        m_impl->normTemp.assign(data, data + count);
        return *this;
    }

    MeshBuilder &MeshBuilder::tangents(const Vec4 *data, uint32_t count) {
        m_impl->tanTemp.assign(data, data + count);
        return *this;
    }

    MeshBuilder &MeshBuilder::bitangents(const Vec3 *data, uint32_t count) {
        (void) data;
        (void) count;
        return *this;
    }

    MeshBuilder &MeshBuilder::uvs(uint8_t index, const Vec2 *data, uint32_t count) {
        if (index == 0)
            m_impl->uv0Temp.assign(data, data + count);
        else if (index == 1)
            m_impl->uv1Temp.assign(data, data + count);
        return *this;
    }

    MeshBuilder &MeshBuilder::colors(uint8_t index, const Vec4 *data, uint32_t count) {
        if (index == 0)
            m_impl->colorTemp.assign(data, data + count);
        return *this;
    }

    MeshBuilder &MeshBuilder::joints(uint8_t index, const uint8_t *data, uint32_t count) {
        if (index == 0)
            m_impl->jointTemp.assign(data, data + count * 4);
        return *this;
    }

    MeshBuilder &MeshBuilder::joints(uint8_t index, const uint16_t *data, uint32_t count) {
        if (index == 0) {
            m_impl->jointTemp.resize(count * 4);
            for (uint32_t i = 0; i < count * 4; ++i) {
                m_impl->jointTemp[i] = static_cast<uint8_t>(data[i]);
            }
        }
        return *this;
    }

    MeshBuilder &MeshBuilder::weights(uint8_t index, const Vec4 *data, uint32_t count) {
        if (index == 0)
            m_impl->weightTemp.assign(data, data + count);
        return *this;
    }

    MeshBuilder &MeshBuilder::indices(const uint16_t *data, uint32_t count) {
        m_impl->indices.set(data, count);
        m_impl->use32bitIndices = false;
        return *this;
    }

    MeshBuilder &MeshBuilder::indices(const uint32_t *data, uint32_t count) {
        m_impl->indices.set(data, count);
        m_impl->use32bitIndices = true;
        return *this;
    }

    MeshBuilder &MeshBuilder::addSubMesh(uint32_t indexOffset, uint32_t indexCount, uint32_t baseVertex,
                                         uint32_t materialIdx) {
        SubMesh sm;
        sm.indexOffset = indexOffset;
        sm.indexCount = indexCount;
        sm.baseVertex = baseVertex;
        sm.materialIdx = materialIdx;
        m_impl->submeshes.push_back(sm);
        return *this;
    }

    MeshBuilder &MeshBuilder::setSkeleton(SkeletonHandle skeleton) {
        m_impl->skeleton = skeleton;
        return *this;
    }

    MeshBuilder &MeshBuilder::setInverseBindPoses(const Mat4 *data, uint32_t count) {
        m_impl->inverseBindPoses.assign(data, data + count);
        return *this;
    }

    MeshBuilder &MeshBuilder::setName(const std::string &name) {
        m_impl->name = name;
        return *this;
    }

    MeshBuilder &MeshBuilder::setFlags(uint32_t flags) {
        m_impl->flags = flags;
        return *this;
    }

    MeshData MeshBuilder::build() {
        MeshData data;

        const uint32_t n = m_impl->vertexCount;
        if (n == 0)
            return data;

        VertexLayout layout = m_impl->layoutSet ? m_impl->layout : VertexLayout::StaticMesh();

        bool hasJoints = !m_impl->jointTemp.empty();
        bool hasWeights = !m_impl->weightTemp.empty();
        if ((hasJoints || hasWeights) && !m_impl->layoutSet) {
            layout = VertexLayout::SkinnedMesh();
        }

        m_impl->vertices = VertexBuffer::create(layout, n);

        if (!m_impl->posTemp.empty()) {
            m_impl->vertices.setPositions(m_impl->posTemp.data());
        }
        if (!m_impl->normTemp.empty()) {
            m_impl->vertices.setNormals(m_impl->normTemp.data());
        }
        if (!m_impl->tanTemp.empty()) {
            m_impl->vertices.setTangents(m_impl->tanTemp.data());
        }
        if (!m_impl->uv0Temp.empty()) {
            m_impl->vertices.setUVs(0, m_impl->uv0Temp.data());
        }
        if (!m_impl->uv1Temp.empty()) {
            m_impl->vertices.setUVs(1, m_impl->uv1Temp.data());
        }

        if (layout.has(VertexSem::Color0) && m_impl->colorTemp.empty()) {
            m_impl->colorTemp.resize(n, Vec4(1.0f));
        }
        if (!m_impl->colorTemp.empty()) {
            m_impl->vertices.setColors(0, m_impl->colorTemp.data());
        }
        if (!m_impl->jointTemp.empty()) {
            m_impl->vertices.setJoints(0, m_impl->jointTemp.data());
        }
        if (!m_impl->weightTemp.empty()) {
            m_impl->vertices.setWeights(0, m_impl->weightTemp.data());
        }

        data.vertices = std::move(m_impl->vertices);
        data.indices = std::move(m_impl->indices);
        data.submeshes = std::move(m_impl->submeshes);
        data.skeleton = m_impl->skeleton;
        data.inverseBindPoses = std::move(m_impl->inverseBindPoses);
        data.name = std::move(m_impl->name);
        data.flags = m_impl->flags;

        if (!data.submeshes.empty()) {
            data.bounds = data.submeshes[0].bounds;
            for (size_t i = 1; i < data.submeshes.size(); ++i) {
                data.bounds.min = glm::min(data.bounds.min, data.submeshes[i].bounds.min);
                data.bounds.max = glm::max(data.bounds.max, data.submeshes[i].bounds.max);
            }
        } else if (!m_impl->posTemp.empty()) {
            data.bounds.min = Vec3(FLT_MAX);
            data.bounds.max = Vec3(-FLT_MAX);
            for (const auto &p: m_impl->posTemp) {
                data.bounds.min = glm::min(data.bounds.min, p);
                data.bounds.max = glm::max(data.bounds.max, p);
            }
        }

        return data;
    }

    void MeshBuilder::reset() { m_impl = std::make_unique<Impl>(); }

    void MeshData::calculateBounds() {
        if (vertices.vertexCount() == 0)
            return;

        bounds.min = Vec3(FLT_MAX);
        bounds.max = Vec3(-FLT_MAX);

        const VertexAttr *posAttr = vertices.layout().find(VertexSem::Position);
        if (!posAttr)
            return;

        const uint8_t *data = vertices.data(posAttr->slot);
        uint32_t stride = vertices.layout().stride(posAttr->slot);

        for (uint32_t i = 0; i < vertices.vertexCount(); ++i) {
            const Vec3 *pos = reinterpret_cast<const Vec3 *>(data + i * stride + posAttr->offset);
            bounds.min = glm::min(bounds.min, *pos);
            bounds.max = glm::max(bounds.max, *pos);
        }
    }

    void MeshData::calculateNormals() {
    }

    void MeshData::calculateTangents() {
    }

    void MeshData::serialize(std::vector<uint8_t> &out) const {
        MeshFileHeader header;
        header.vertexCount = vertices.vertexCount();
        header.indexCount = indices.indexCount();
        header.submeshCount = static_cast<uint32_t>(submeshes.size());
        header.boneCount = static_cast<uint32_t>(inverseBindPoses.size());
        header.use32bitIndices = indices.is32bit() ? 1 : 0;
        header.attrCount = vertices.layout().attributeCount();
        header.flags = flags;
        header.boundsMin[0] = bounds.min.x;
        header.boundsMin[1] = bounds.min.y;
        header.boundsMin[2] = bounds.min.z;
        header.boundsMax[0] = bounds.max.x;
        header.boundsMax[1] = bounds.max.y;
        header.boundsMax[2] = bounds.max.z;
        header.nameLength = static_cast<uint32_t>(name.size());

        const size_t attrDataSize = header.attrCount * sizeof(VertexAttr);
        const size_t vertexDataSize = vertices.totalByteSize();
        const size_t indexDataSize = indices.byteSize();

        out.resize(sizeof(header) + attrDataSize + vertexDataSize + indexDataSize +
                   submeshes.size() * sizeof(SubMesh) + inverseBindPoses.size() * sizeof(Mat4) +
                   name.size());

        uint8_t *ptr = out.data();

        std::memcpy(ptr, &header, sizeof(header));
        ptr += sizeof(header);

        std::memcpy(ptr, vertices.layout().attributes(), attrDataSize);
        ptr += attrDataSize;

        std::memcpy(ptr, vertices.data(0), vertexDataSize);
        ptr += vertexDataSize;

        std::memcpy(ptr, indices.data(), indexDataSize);
        ptr += indexDataSize;

        for (const auto &sm: submeshes) {
            std::memcpy(ptr, &sm, sizeof(SubMesh));
            ptr += sizeof(SubMesh);
        }

        for (const auto &ibm: inverseBindPoses) {
            std::memcpy(ptr, &ibm, sizeof(Mat4));
            ptr += sizeof(Mat4);
        }

        if (!name.empty()) {
            std::memcpy(ptr, name.data(), name.size());
        }
    }

    bool MeshData::deserialize(const uint8_t *data, size_t size, MeshData &out) {
        if (size < sizeof(MeshFileHeader)) {
            std::cerr << "[MeshData] deserialize failed: size=" << size << " < sizeof(header)=" << sizeof(MeshFileHeader) << std::endl;
            return false;
        }

        MeshFileHeader header;
        std::memcpy(&header, data, sizeof(header));

        std::cout << "[MeshData] header: magic=0x" << std::hex << header.magic
                  << ", version=" << std::dec << header.version
                  << ", vertices=" << header.vertexCount
                  << ", indices=" << header.indexCount
                  << std::endl;

        if (header.magic != 0x48534D53) {
            std::cerr << "[MeshData] Bad magic: expected 0x48534D53, got 0x"
                      << std::hex << header.magic << std::dec << std::endl;
            return false;
        }

        size_t headerSize = sizeof(MeshFileHeader);
        if (header.version < 2) {
            headerSize = offsetof(MeshFileHeader, flags);
            header.flags = 0;
        }

        const uint8_t *ptr = data + headerSize;
        size_t offset = headerSize;

        const size_t attrDataSize = header.attrCount * sizeof(VertexAttr);
        if (offset + attrDataSize > size)
            return false;

        std::vector<VertexAttr> attrs(header.attrCount);
        std::memcpy(attrs.data(), ptr, attrDataSize);
        ptr += attrDataSize;
        offset += attrDataSize;

        VertexLayout::Builder builder;
        for (const auto &attr: attrs) {
            builder.add(attr.semantic, attr.type, attr.slot);
            builder.setOffset(attr.semantic, attr.offset);
        }
        VertexLayout layout = builder.buildPreserveOffset();

        const size_t vertexDataSize = layout.stride(0) * header.vertexCount;
        if (offset + vertexDataSize > size)
            return false;

        out.vertices = VertexBuffer::create(layout, header.vertexCount);
        std::memcpy(out.vertices.data(0), ptr, vertexDataSize);
        ptr += vertexDataSize;
        offset += vertexDataSize;

        const size_t indexDataSize = header.indexCount * (header.use32bitIndices ? 4 : 2);
        if (offset + indexDataSize > size)
            return false;

        if (header.use32bitIndices) {
            out.indices = IndexBuffer::create32(header.indexCount);
        } else {
            out.indices = IndexBuffer::create16(header.indexCount);
        }
        std::memcpy(out.indices.data(), ptr, indexDataSize);
        ptr += indexDataSize;

        out.submeshes.resize(header.submeshCount);
        for (uint32_t i = 0; i < header.submeshCount; ++i) {
            std::memcpy(&out.submeshes[i], ptr, sizeof(SubMesh));
            ptr += sizeof(SubMesh);
        }

        out.inverseBindPoses.resize(header.boneCount);
        for (uint32_t i = 0; i < header.boneCount; ++i) {
            std::memcpy(&out.inverseBindPoses[i], ptr, sizeof(Mat4));
            ptr += sizeof(Mat4);
        }

        out.bounds.min = Vec3(header.boundsMin[0], header.boundsMin[1], header.boundsMin[2]);
        out.bounds.max = Vec3(header.boundsMax[0], header.boundsMax[1], header.boundsMax[2]);
        out.flags = header.flags;

        if (header.nameLength > 0) {
            out.name.assign(reinterpret_cast<const char *>(ptr), header.nameLength);
        }

        return true;
    }

    MeshData MeshData::merge(const std::vector<MeshData> &meshes) {
        MeshData result;
        if (meshes.empty())
            return result;

        uint32_t totalVerts = 0;
        uint32_t totalIndices = 0;
        for (const auto &m: meshes) {
            totalVerts += m.vertices.vertexCount();
            totalIndices += m.indices.indexCount();
        }

        VertexLayout layout = meshes[0].vertices.layout();
        result.vertices = VertexBuffer::create(layout, totalVerts);

        bool use32 = totalVerts > 65535;
        if (use32) {
            result.indices = IndexBuffer::create32(totalIndices);
        } else {
            result.indices = IndexBuffer::create16(totalIndices);
        }

        uint32_t vertOffset = 0;
        uint32_t idxOffset = 0;
        uint32_t baseVertex = 0;

        for (const auto &m: meshes) {
            const uint8_t *srcData = m.vertices.data(0);
            uint32_t srcStride = m.vertices.layout().stride(0);
            uint32_t dstStride = result.vertices.layout().stride(0);

            uint8_t *dstData = result.vertices.data(0);
            for (uint32_t i = 0; i < m.vertices.vertexCount(); ++i) {
                size_t copySize = std::min(srcStride, dstStride);
                memcpy(dstData + (vertOffset + i) * dstStride, srcData + i * srcStride, copySize);
            }

            for (uint32_t i = 0; i < m.indices.indexCount(); ++i) {
                uint32_t idx = m.indices.get(i) + baseVertex;
                if (use32) {
                    result.indices.set(idxOffset + i, idx);
                } else {
                    result.indices.set(idxOffset + i, static_cast<uint16_t>(idx));
                }
            }

            for (const auto &sm: m.submeshes) {
                SubMesh newSm = sm;
                newSm.indexOffset += idxOffset;
                newSm.baseVertex += baseVertex;
                result.submeshes.push_back(newSm);
            }

            vertOffset += m.vertices.vertexCount();
            idxOffset += m.indices.indexCount();
            baseVertex += m.vertices.vertexCount();
        }

        result.calculateBounds();
        return result;
    }

    // =========================================================================
    //  Procedural mesh generators
    // =========================================================================

    MeshData GenPlaneData(float w, float h, int sx, int sz) {
        MeshBuilder builder;
        builder.useStaticMeshLayout();

        const int vertsX = sx + 1;
        const int vertsZ = sz + 1;
        const int vertexCount = vertsX * vertsZ;
        const int indexCount = sx * sz * 6;

        std::vector<Vec3> positions(vertexCount);
        std::vector<Vec3> normals(vertexCount);
        std::vector<Vec2> uvs(vertexCount);
        std::vector<uint16_t> indices(indexCount);

        const float halfW = w * 0.5f;
        const float halfH = h * 0.5f;
        const float stepX = w / sx;
        const float stepZ = h / sz;

        for (int iz = 0; iz < vertsZ; ++iz) {
            for (int ix = 0; ix < vertsX; ++ix) {
                int i = iz * vertsX + ix;
                float x = -halfW + ix * stepX;
                float z = -halfH + iz * stepZ;

                positions[i] = Vec3(x, 0, z);
                normals[i] = Vec3(0, 1, 0);
                uvs[i] = Vec2(static_cast<float>(ix) / sx, static_cast<float>(iz) / sz);
            }
        }

        int idx = 0;
        for (int iz = 0; iz < sz; ++iz) {
            for (int ix = 0; ix < sx; ++ix) {
                int v0 = iz * vertsX + ix;
                int v1 = v0 + 1;
                int v2 = v0 + vertsX;
                int v3 = v2 + 1;

                indices[idx++] = static_cast<uint16_t>(v0);
                indices[idx++] = static_cast<uint16_t>(v2);
                indices[idx++] = static_cast<uint16_t>(v1);
                indices[idx++] = static_cast<uint16_t>(v1);
                indices[idx++] = static_cast<uint16_t>(v2);
                indices[idx++] = static_cast<uint16_t>(v3);
            }
        }

        builder.positions(positions.data(), vertexCount)
                .normals(normals.data(), vertexCount)
                .uv0(uvs.data(), vertexCount)
                .indices(indices.data(), indexCount);

        std::vector<Vec4> colors(vertexCount, Vec4(1.0f));
        builder.colors(0, colors.data(), vertexCount);

        MeshData data = builder.build();
        data.bounds.min = Vec3(-halfW, 0, -halfH);
        data.bounds.max = Vec3(halfW, 0, halfH);

        return data;
    }

    MeshData GenCubeData(float w, float h, float d) {
        MeshBuilder builder;
        builder.useStaticMeshLayout();

        const int vertexCount = 24;
        const int indexCount = 36;

        std::vector<Vec3> positions(vertexCount);
        std::vector<Vec3> normals(vertexCount);
        std::vector<Vec2> uvs(vertexCount);
        std::vector<uint16_t> indices(indexCount);

        const float hw = w * 0.5f, hh = h * 0.5f, hd = d * 0.5f;

        Vec3 faceVerts[6][4] = {
            {{-hw, -hh, hd}, {hw, -hh, hd}, {hw, hh, hd}, {-hw, hh, hd}},
            {{hw, -hh, -hd}, {-hw, -hh, -hd}, {-hw, hh, -hd}, {hw, hh, -hd}},
            {{-hw, hh, hd}, {hw, hh, hd}, {hw, hh, -hd}, {-hw, hh, -hd}},
            {{-hw, -hh, -hd}, {hw, -hh, -hd}, {hw, -hh, hd}, {-hw, -hh, hd}},
            {{hw, -hh, hd}, {hw, -hh, -hd}, {hw, hh, -hd}, {hw, hh, hd}},
            {{-hw, -hh, -hd}, {-hw, -hh, hd}, {-hw, hh, hd}, {-hw, hh, -hd}}
        };

        Vec3 faceNormals[6] = {{0, 0, 1}, {0, 0, -1}, {0, 1, 0}, {0, -1, 0}, {1, 0, 0}, {-1, 0, 0}};

        Vec2 faceUVs[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};

        int v = 0;
        for (int f = 0; f < 6; ++f) {
            for (int i = 0; i < 4; ++i) {
                positions[v] = faceVerts[f][i];
                normals[v] = faceNormals[f];
                uvs[v] = faceUVs[i];
                ++v;
            }
        }

        uint16_t quadIdx[] = {0, 1, 2, 0, 2, 3};
        int idx = 0;
        for (int f = 0; f < 6; ++f) {
            int base = f * 4;
            for (int i = 0; i < 6; ++i) {
                indices[idx++] = static_cast<uint16_t>(base + quadIdx[i]);
            }
        }

        builder.positions(positions.data(), vertexCount)
                .normals(normals.data(), vertexCount)
                .uv0(uvs.data(), vertexCount)
                .indices(indices.data(), indexCount);

        MeshData data = builder.build();
        data.bounds.min = Vec3(-hw, -hh, -hd);
        data.bounds.max = Vec3(hw, hh, hd);

        return data;
    }

    MeshData GenSphereData(float r, int rings, int slices) {
        MeshBuilder builder;
        builder.useStaticMeshLayout();

        const int vertexCount = (rings + 1) * (slices + 1);
        const int indexCount = rings * slices * 6;

        std::vector<Vec3> positions(vertexCount);
        std::vector<Vec3> normals(vertexCount);
        std::vector<Vec2> uvs(vertexCount);
        std::vector<uint16_t> indices(indexCount);

        int v = 0;
        for (int ring = 0; ring <= rings; ++ring) {
            float phi = PI * ring / rings;
            float y = std::cos(phi);
            float ringRadius = std::sin(phi);

            for (int slice = 0; slice <= slices; ++slice) {
                float theta = 2.0f * PI * slice / slices;
                float x = ringRadius * std::cos(theta);
                float z = ringRadius * std::sin(theta);

                positions[v] = Vec3(x * r, y * r, z * r);
                normals[v] = Vec3(x, y, z);
                uvs[v] = Vec2(static_cast<float>(slice) / slices, static_cast<float>(ring) / rings);
                ++v;
            }
        }

        int idx = 0;
        for (int ring = 0; ring < rings; ++ring) {
            for (int slice = 0; slice < slices; ++slice) {
                int v0 = ring * (slices + 1) + slice;
                int v1 = v0 + 1;
                int v2 = v0 + slices + 1;
                int v3 = v2 + 1;

                indices[idx++] = static_cast<uint16_t>(v0);
                indices[idx++] = static_cast<uint16_t>(v1);
                indices[idx++] = static_cast<uint16_t>(v2);
                indices[idx++] = static_cast<uint16_t>(v1);
                indices[idx++] = static_cast<uint16_t>(v3);
                indices[idx++] = static_cast<uint16_t>(v2);
            }
        }

        builder.positions(positions.data(), vertexCount)
                .normals(normals.data(), vertexCount)
                .uv0(uvs.data(), vertexCount)
                .indices(indices.data(), indexCount);

        MeshData data = builder.build();
        data.bounds.min = Vec3(-r, -r, -r);
        data.bounds.max = Vec3(r, r, r);

        return data;
    }

    MeshData GenHemiSphereData(float r, int rings, int slices) {
        MeshBuilder builder;
        builder.useStaticMeshLayout();

        const int vertexCount = (rings + 1) * (slices + 1);
        const int indexCount = rings * slices * 6;

        std::vector<Vec3> positions(vertexCount);
        std::vector<Vec3> normals(vertexCount);
        std::vector<Vec2> uvs(vertexCount);
        std::vector<uint16_t> indices(indexCount);

        int v = 0;
        for (int ring = 0; ring <= rings; ++ring) {
            float phi = 0.5f * PI * ring / rings;
            float y = std::cos(phi);
            float ringRadius = std::sin(phi);

            for (int slice = 0; slice <= slices; ++slice) {
                float theta = 2.0f * PI * slice / slices;
                float x = ringRadius * std::cos(theta);
                float z = ringRadius * std::sin(theta);

                positions[v] = Vec3(x * r, y * r, z * r);
                normals[v] = Vec3(x, y, z);
                uvs[v] = Vec2(static_cast<float>(slice) / slices, static_cast<float>(ring) / rings);
                ++v;
            }
        }

        int idx = 0;
        for (int ring = 0; ring < rings; ++ring) {
            for (int slice = 0; slice < slices; ++slice) {
                int v0 = ring * (slices + 1) + slice;
                int v1 = v0 + 1;
                int v2 = v0 + slices + 1;
                int v3 = v2 + 1;

                indices[idx++] = static_cast<uint16_t>(v0);
                indices[idx++] = static_cast<uint16_t>(v1);
                indices[idx++] = static_cast<uint16_t>(v2);
                indices[idx++] = static_cast<uint16_t>(v1);
                indices[idx++] = static_cast<uint16_t>(v3);
                indices[idx++] = static_cast<uint16_t>(v2);
            }
        }

        builder.positions(positions.data(), vertexCount)
                .normals(normals.data(), vertexCount)
                .uv0(uvs.data(), vertexCount)
                .indices(indices.data(), indexCount);

        MeshData data = builder.build();
        data.bounds.min = Vec3(-r, 0, -r);
        data.bounds.max = Vec3(r, r, r);

        return data;
    }

    MeshData GenCylinderData(float r, float h, int slices) {
        MeshBuilder builder;
        builder.useStaticMeshLayout();

        const float halfH = h * 0.5f;
        const int vertexCount = 4 * (slices + 1);
        const int indexCount = slices * 6 + slices * 6;

        std::vector<Vec3> positions(vertexCount);
        std::vector<Vec3> normals(vertexCount);
        std::vector<Vec2> uvs(vertexCount);
        std::vector<uint16_t> indices(indexCount);

        int v = 0;

        for (int slice = 0; slice <= slices; ++slice) {
            float theta = 2.0f * PI * slice / slices;
            float x = std::cos(theta);
            float z = std::sin(theta);

            positions[v] = Vec3(x * r, -halfH, z * r);
            normals[v] = Vec3(x, 0, z);
            uvs[v] = Vec2(static_cast<float>(slice) / slices, 0);
            ++v;
        }

        for (int slice = 0; slice <= slices; ++slice) {
            float theta = 2.0f * PI * slice / slices;
            float x = std::cos(theta);
            float z = std::sin(theta);

            positions[v] = Vec3(x * r, halfH, z * r);
            normals[v] = Vec3(x, 0, z);
            uvs[v] = Vec2(static_cast<float>(slice) / slices, 1);
            ++v;
        }

        for (int slice = 0; slice <= slices; ++slice) {
            float theta = 2.0f * PI * slice / slices;
            float x = std::cos(theta);
            float z = std::sin(theta);

            positions[v] = Vec3(x * r, -halfH, z * r);
            normals[v] = Vec3(0, -1, 0);
            uvs[v] = Vec2(static_cast<float>(slice) / slices, 0);
            ++v;
        }

        for (int slice = 0; slice <= slices; ++slice) {
            float theta = 2.0f * PI * slice / slices;
            float x = std::cos(theta);
            float z = std::sin(theta);

            positions[v] = Vec3(x * r, halfH, z * r);
            normals[v] = Vec3(0, 1, 0);
            uvs[v] = Vec2(static_cast<float>(slice) / slices, 1);
            ++v;
        }

        int idx = 0;
        for (int slice = 0; slice < slices; ++slice) {
            int v0 = slice;
            int v1 = slice + 1;
            int v2 = slice + slices + 1;
            int v3 = v2 + 1;

            indices[idx++] = static_cast<uint16_t>(v0);
            indices[idx++] = static_cast<uint16_t>(v1);
            indices[idx++] = static_cast<uint16_t>(v2);
            indices[idx++] = static_cast<uint16_t>(v1);
            indices[idx++] = static_cast<uint16_t>(v3);
            indices[idx++] = static_cast<uint16_t>(v2);
        }

        int bottomBase = 2 * (slices + 1);
        int topBase = 3 * (slices + 1);
        for (int slice = 0; slice < slices; ++slice) {
            indices[idx++] = static_cast<uint16_t>(bottomBase);
            indices[idx++] = static_cast<uint16_t>(bottomBase + slice);
            indices[idx++] = static_cast<uint16_t>(bottomBase + slice + 1);

            indices[idx++] = static_cast<uint16_t>(topBase);
            indices[idx++] = static_cast<uint16_t>(topBase + slice + 1);
            indices[idx++] = static_cast<uint16_t>(topBase + slice);
        }

        builder.positions(positions.data(), vertexCount)
                .normals(normals.data(), vertexCount)
                .uv0(uvs.data(), vertexCount)
                .indices(indices.data(), indexCount);

        MeshData data = builder.build();
        data.bounds.min = Vec3(-r, -halfH, -r);
        data.bounds.max = Vec3(r, halfH, r);

        return data;
    }

    MeshData GenConeData(float r, float h, int slices) {
        MeshBuilder builder;
        builder.useStaticMeshLayout();

        const float halfH = h * 0.5f;
        const int vertexCount = 2 * (slices + 1) + 1;
        const int indexCount = slices * 3 + slices * 3;

        std::vector<Vec3> positions(vertexCount);
        std::vector<Vec3> normals(vertexCount);
        std::vector<Vec2> uvs(vertexCount);
        std::vector<uint16_t> indices(indexCount);

        int v = 0;

        for (int slice = 0; slice <= slices; ++slice) {
            float theta = 2.0f * PI * slice / slices;
            float x = std::cos(theta);
            float z = std::sin(theta);

            positions[v] = Vec3(x * r, -halfH, z * r);
            normals[v] = Vec3(x, 0, z);
            uvs[v] = Vec2(static_cast<float>(slice) / slices, 0);
            ++v;
        }

        for (int slice = 0; slice <= slices; ++slice) {
            float theta = 2.0f * PI * slice / slices;
            float x = std::cos(theta);
            float z = std::sin(theta);

            positions[v] = Vec3(0, halfH, 0);
            normals[v] = Vec3(x, 0, z);
            uvs[v] = Vec2(static_cast<float>(slice) / slices, 1);
            ++v;
        }

        positions[v] = Vec3(0, -halfH, 0);
        normals[v] = Vec3(0, -1, 0);
        uvs[v] = Vec2(0.5f, 0.5f);

        int idx = 0;
        int topBase = slices + 1;
        for (int slice = 0; slice < slices; ++slice) {
            indices[idx++] = static_cast<uint16_t>(slice);
            indices[idx++] = static_cast<uint16_t>(slice + 1);
            indices[idx++] = static_cast<uint16_t>(topBase + slice);
        }

        int bottomCenter = 2 * (slices + 1);
        for (int slice = 0; slice < slices; ++slice) {
            indices[idx++] = static_cast<uint16_t>(bottomCenter);
            indices[idx++] = static_cast<uint16_t>(slice);
            indices[idx++] = static_cast<uint16_t>(slice + 1);
        }

        builder.positions(positions.data(), vertexCount)
                .normals(normals.data(), vertexCount)
                .uv0(uvs.data(), vertexCount)
                .indices(indices.data(), indexCount);

        MeshData data = builder.build();
        data.bounds.min = Vec3(-r, -halfH, -r);
        data.bounds.max = Vec3(r, halfH, r);

        return data;
    }

    MeshData GenTorusData(float r, float tube, int rseg, int tseg) {
        MeshBuilder builder;
        builder.useStaticMeshLayout();

        const int vertexCount = (rseg + 1) * (tseg + 1);
        const int indexCount = rseg * tseg * 6;

        std::vector<Vec3> positions(vertexCount);
        std::vector<Vec3> normals(vertexCount);
        std::vector<Vec2> uvs(vertexCount);
        std::vector<uint16_t> indices(indexCount);

        int v = 0;
        for (int i = 0; i <= rseg; ++i) {
            float u = 2.0f * PI * i / rseg;
            float cosU = std::cos(u);
            float sinU = std::sin(u);

            for (int j = 0; j <= tseg; ++j) {
                float vAngle = 2.0f * PI * j / tseg;
                float cosV = std::cos(vAngle);
                float sinV = std::sin(vAngle);

                float x = (r + tube * cosV) * cosU;
                float y = tube * sinV;
                float z = (r + tube * cosV) * sinU;

                positions[v] = Vec3(x, y, z);
                normals[v] = Vec3(cosV * cosU, sinV, cosV * sinU);
                uvs[v] = Vec2(static_cast<float>(i) / rseg, static_cast<float>(j) / tseg);
                ++v;
            }
        }

        int idx = 0;
        for (int i = 0; i < rseg; ++i) {
            for (int j = 0; j < tseg; ++j) {
                int v0 = i * (tseg + 1) + j;
                int v1 = v0 + 1;
                int v2 = v0 + tseg + 1;
                int v3 = v2 + 1;

                indices[idx++] = static_cast<uint16_t>(v0);
                indices[idx++] = static_cast<uint16_t>(v1);
                indices[idx++] = static_cast<uint16_t>(v2);
                indices[idx++] = static_cast<uint16_t>(v1);
                indices[idx++] = static_cast<uint16_t>(v3);
                indices[idx++] = static_cast<uint16_t>(v2);
            }
        }

        builder.positions(positions.data(), vertexCount)
                .normals(normals.data(), vertexCount)
                .uv0(uvs.data(), vertexCount)
                .indices(indices.data(), indexCount);

        MeshData data = builder.build();
        data.bounds.min = Vec3(-r - tube, -tube, -r - tube);
        data.bounds.max = Vec3(r + tube, tube, r + tube);

        return data;
    }

    MeshData GenCapsuleData(float r, float h, int rings, int slices) {
        MeshBuilder builder;
        builder.useStaticMeshLayout();

        const float cylinderH = h - 2 * r;
        const int hemiRings = rings / 2;
        const float halfCylH = cylinderH * 0.5f;

        const int topVertexCount = (hemiRings + 1) * (slices + 1);
        const int cylVertexCount = 2 * (slices + 1);
        const int bottomVertexCount = (hemiRings + 1) * (slices + 1);
        const int vertexCount = topVertexCount + cylVertexCount + bottomVertexCount;

        const int indexCount = (hemiRings * slices * 6) * 2 + slices * 6;

        std::vector<Vec3> positions(vertexCount);
        std::vector<Vec3> normals(vertexCount);
        std::vector<Vec2> uvs(vertexCount);
        std::vector<uint16_t> indices(indexCount);

        int v = 0;

        for (int ring = 0; ring <= hemiRings; ++ring) {
            float phi = 0.5f * PI * ring / hemiRings;
            float y = std::cos(phi);
            float ringRadius = std::sin(phi);

            for (int slice = 0; slice <= slices; ++slice) {
                float theta = 2.0f * PI * slice / slices;
                float x = ringRadius * std::cos(theta);
                float z = ringRadius * std::sin(theta);

                positions[v] = Vec3(x * r, y * r + halfCylH + r, z * r);
                normals[v] = Vec3(x, y, z);
                uvs[v] = Vec2(static_cast<float>(slice) / slices, static_cast<float>(ring) / hemiRings);
                ++v;
            }
        }

        for (int slice = 0; slice <= slices; ++slice) {
            float theta = 2.0f * PI * slice / slices;
            float x = std::cos(theta);
            float z = std::sin(theta);

            positions[v] = Vec3(x * r, -halfCylH, z * r);
            normals[v] = Vec3(x, 0, z);
            uvs[v] = Vec2(static_cast<float>(slice) / slices, 0);
            ++v;
        }

        for (int slice = 0; slice <= slices; ++slice) {
            float theta = 2.0f * PI * slice / slices;
            float x = std::cos(theta);
            float z = std::sin(theta);

            positions[v] = Vec3(x * r, halfCylH, z * r);
            normals[v] = Vec3(x, 0, z);
            uvs[v] = Vec2(static_cast<float>(slice) / slices, 1);
            ++v;
        }

        for (int ring = 0; ring <= hemiRings; ++ring) {
            float phi = 0.5f * PI + 0.5f * PI * ring / hemiRings;
            float y = std::cos(phi);
            float ringRadius = std::sin(phi);

            for (int slice = 0; slice <= slices; ++slice) {
                float theta = 2.0f * PI * slice / slices;
                float x = ringRadius * std::cos(theta);
                float z = ringRadius * std::sin(theta);

                positions[v] = Vec3(x * r, y * r - halfCylH - r, z * r);
                normals[v] = Vec3(x, y, z);
                uvs[v] = Vec2(static_cast<float>(slice) / slices, static_cast<float>(ring) / hemiRings);
                ++v;
            }
        }

        int idx = 0;

        for (int ring = 0; ring < hemiRings; ++ring) {
            for (int slice = 0; slice < slices; ++slice) {
                int v0 = ring * (slices + 1) + slice;
                int v1 = v0 + 1;
                int v2 = v0 + slices + 1;
                int v3 = v2 + 1;

                indices[idx++] = static_cast<uint16_t>(v0);
                indices[idx++] = static_cast<uint16_t>(v1);
                indices[idx++] = static_cast<uint16_t>(v2);
                indices[idx++] = static_cast<uint16_t>(v1);
                indices[idx++] = static_cast<uint16_t>(v3);
                indices[idx++] = static_cast<uint16_t>(v2);
            }
        }

        int cylBottomBase = topVertexCount;
        int cylTopBase = topVertexCount + slices + 1;
        for (int slice = 0; slice < slices; ++slice) {
            int v0 = cylBottomBase + slice;
            int v1 = v0 + 1;
            int v2 = cylTopBase + slice;
            int v3 = v2 + 1;

            indices[idx++] = static_cast<uint16_t>(v0);
            indices[idx++] = static_cast<uint16_t>(v1);
            indices[idx++] = static_cast<uint16_t>(v2);
            indices[idx++] = static_cast<uint16_t>(v1);
            indices[idx++] = static_cast<uint16_t>(v3);
            indices[idx++] = static_cast<uint16_t>(v2);
        }

        int bottomBase = topVertexCount + cylVertexCount;
        for (int ring = 0; ring < hemiRings; ++ring) {
            for (int slice = 0; slice < slices; ++slice) {
                int v0 = bottomBase + ring * (slices + 1) + slice;
                int v1 = v0 + 1;
                int v2 = v0 + slices + 1;
                int v3 = v2 + 1;

                indices[idx++] = static_cast<uint16_t>(v0);
                indices[idx++] = static_cast<uint16_t>(v1);
                indices[idx++] = static_cast<uint16_t>(v2);
                indices[idx++] = static_cast<uint16_t>(v1);
                indices[idx++] = static_cast<uint16_t>(v3);
                indices[idx++] = static_cast<uint16_t>(v2);
            }
        }

        builder.positions(positions.data(), vertexCount)
                .normals(normals.data(), vertexCount)
                .uv0(uvs.data(), vertexCount)
                .indices(indices.data(), indexCount);

        MeshData data = builder.build();
        const float totalH = cylinderH + 2 * r;
        data.bounds.min = Vec3(-r, -totalH * 0.5f, -r);
        data.bounds.max = Vec3(r, totalH * 0.5f, r);

        return data;
    }

    MeshData GenFullscreenTriData() {
        MeshBuilder builder;
        builder.useStaticMeshLayout();

        Vec3 positions[3] = {Vec3(-1, -1, 0), Vec3(3, -1, 0), Vec3(-1, 3, 0)};
        Vec3 normals[3] = {Vec3(0, 0, 1), Vec3(0, 0, 1), Vec3(0, 0, 1)};
        Vec2 uvs[3] = {Vec2(0, 0), Vec2(2, 0), Vec2(0, 2)};

        builder.positions(positions, 3).normals(normals, 3).uv0(uvs, 3);

        MeshData data = builder.build();
        data.bounds.min = Vec3(-1, -1, 0);
        data.bounds.max = Vec3(3, 3, 0);

        return data;
    }

    MeshData GenTriangleData(float size) {
        MeshBuilder builder;
        builder.useStaticMeshLayout();

        float s = size * 0.5f;

        Vec3 positions[3] = {Vec3(0, s, 0), Vec3(s, -s, 0), Vec3(-s, -s, 0)};
        Vec3 normals[3] = {Vec3(0, 0, 1), Vec3(0, 0, 1), Vec3(0, 0, 1)};
        Vec2 uvs[3] = {Vec2(0.5f, 1.0f), Vec2(1.0f, 0.0f), Vec2(0.0f, 0.0f)};

        builder.positions(positions, 3).normals(normals, 3).uv0(uvs, 3);

        MeshData data = builder.build();
        data.bounds.min = Vec3(-s, -s, 0);
        data.bounds.max = Vec3(s, s, 0);

        return data;
    }
} // namespace spt3d
