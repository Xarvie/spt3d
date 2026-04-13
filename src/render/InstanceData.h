#pragma once

#include "../Types.h"
#include "../Handle.h"

#include <cstdint>
#include <cstring>

namespace spt3d {

struct alignas(16) InstanceData3D {
    Vec4 modelCol0;
    Vec4 modelCol1;
    Vec4 modelCol2;
    Vec4 color;

    void setTransform(const Mat4& m) {
        modelCol0 = Vec4(m[0][0], m[0][1], m[0][2], m[3][0]);
        modelCol1 = Vec4(m[1][0], m[1][1], m[1][2], m[3][1]);
        modelCol2 = Vec4(m[2][0], m[2][1], m[2][2], m[3][2]);
    }

    void setColor(const Vec4& c) {
        color = c;
    }

    void setColor(Color c) {
        color = ToVec4(c);
    }

    Mat4 getTransform() const {
        Mat4 m(1.0f);
        m[0] = Vec4(modelCol0.x, modelCol0.y, modelCol0.z, 0.0f);
        m[1] = Vec4(modelCol1.x, modelCol1.y, modelCol1.z, 0.0f);
        m[2] = Vec4(modelCol2.x, modelCol2.y, modelCol2.z, 0.0f);
        m[3] = Vec4(modelCol0.w, modelCol1.w, modelCol2.w, 1.0f);
        return m;
    }
};

static_assert(sizeof(InstanceData3D) == 64, "InstanceData3D must be 64 bytes");
static_assert(alignof(InstanceData3D) == 16, "InstanceData3D must be 16-byte aligned");

struct BatchKey {
    uint32_t meshValue;
    uint32_t indexOffset;
    uint32_t indexCount;
    uint16_t shaderIdx;
    uint16_t textureIdx[8];
    uint8_t  blendMode;
    uint8_t  passIndex;

    bool operator==(const BatchKey& o) const {
        return meshValue == o.meshValue &&
               indexOffset == o.indexOffset &&
               indexCount == o.indexCount &&
               shaderIdx == o.shaderIdx &&
               textureIdx[0] == o.textureIdx[0] &&
               textureIdx[1] == o.textureIdx[1] &&
               textureIdx[2] == o.textureIdx[2] &&
               textureIdx[3] == o.textureIdx[3] &&
               textureIdx[4] == o.textureIdx[4] &&
               textureIdx[5] == o.textureIdx[5] &&
               textureIdx[6] == o.textureIdx[6] &&
               textureIdx[7] == o.textureIdx[7] &&
               blendMode == o.blendMode &&
               passIndex == o.passIndex;
    }

    bool operator!=(const BatchKey& o) const {
        return !(*this == o);
    }

    bool canBatchWith(const BatchKey& o) const {
        return *this == o;
    }

    static BatchKey fromDrawItem(const struct DrawItem& item);
};

struct Batch {
    BatchKey    key;
    uint32_t    instanceOffset;
    uint16_t    instanceCount;
    uint32_t    drawItemStart;
    uint32_t    drawItemCount;
    uint8_t     flags;
    uint8_t     _pad;
    uint32_t    indexOffset = 0;
    uint32_t    indexCount  = 0;

    enum Flags : uint8_t {
        None     = 0,
        Is3D     = 1 << 0,
        Skinned  = 1 << 2,
    };
};

template<typename InstanceT>
class InstanceBuffer {
public:
    static constexpr uint32_t kDefaultCapacity = 2048;

    InstanceBuffer(uint32_t capacity = kDefaultCapacity) {
        m_data.reserve(capacity);
    }

    void clear() {
        m_data.clear();
    }

    uint32_t add(const InstanceT& instance) {
        uint32_t idx = static_cast<uint32_t>(m_data.size());
        m_data.push_back(instance);
        return idx;
    }

    uint32_t add(const InstanceT* instances, uint32_t count) {
        uint32_t idx = static_cast<uint32_t>(m_data.size());
        m_data.insert(m_data.end(), instances, instances + count);
        return idx;
    }

    InstanceT& operator[](uint32_t i) { return m_data[i]; }
    const InstanceT& operator[](uint32_t i) const { return m_data[i]; }

    InstanceT* data() { return m_data.data(); }
    const InstanceT* data() const { return m_data.data(); }

    uint32_t count() const { return static_cast<uint32_t>(m_data.size()); }
    size_t byteSize() const { return m_data.size() * sizeof(InstanceT); }

    void reserve(uint32_t capacity) {
        m_data.reserve(capacity);
    }

private:
    std::vector<InstanceT> m_data;
};

using InstanceBuffer3D = InstanceBuffer<InstanceData3D>;

} // namespace spt3d
