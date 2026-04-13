#pragma once

#include "../Types.h"
#include "VertexLayout.h"
#include <cstring>
#include <vector>

namespace spt3d {
    class VertexBuffer {
    public:
        enum class State : uint8_t { CPU, GPU, Synced, Dirty };

        static VertexBuffer create(const VertexLayout &layout, uint32_t vertexCount) {
            VertexBuffer vb;
            vb.m_layout = layout;
            vb.m_vertexCount = vertexCount;

            for (int i = 0; i < 4; ++i) {
                if (layout.stride(i) > 0) {
                    vb.m_data[i].resize(static_cast<size_t>(layout.stride(i)) * vertexCount);
                    std::memset(vb.m_data[i].data(), 0, vb.m_data[i].size());
                }
            }

            const VertexAttr *colorAttr = layout.find(VertexSem::Color0);
            if (colorAttr && vertexCount > 0) {
                Vec4 *colors =
                        reinterpret_cast<Vec4 *>(vb.m_data[colorAttr->slot].data() + colorAttr->offset);
                for (uint32_t v = 0; v < vertexCount; ++v) {
                    colors[v] = Vec4(1.0f);
                }
            }

            return vb;
        }

        VertexBuffer() = default;

        VertexBuffer(VertexBuffer &&) noexcept = default;

        VertexBuffer &operator=(VertexBuffer &&) noexcept = default;

        VertexBuffer(const VertexBuffer &) = delete;

        VertexBuffer &operator=(const VertexBuffer &) = delete;

        VertexBuffer &setPositions(const Vec3 *data) {
            return setAttribute(VertexSem::Position, data, sizeof(Vec3));
        }

        VertexBuffer &setPositions(const float *data, uint32_t componentCount) {
            return setAttribute(VertexSem::Position, data, componentCount * sizeof(float));
        }

        VertexBuffer &setNormals(const Vec3 *data) {
            return setAttribute(VertexSem::Normal, data, sizeof(Vec3));
        }

        VertexBuffer &setNormals(const float *data) {
            return setAttribute(VertexSem::Normal, data, 3 * sizeof(float));
        }

        VertexBuffer &setTangents(const Vec4 *data) {
            return setAttribute(VertexSem::Tangent, data, sizeof(Vec4));
        }

        VertexBuffer &setTangents(const float *data) {
            return setAttribute(VertexSem::Tangent, data, 4 * sizeof(float));
        }

        VertexBuffer &setBitangents(const Vec3 *data) {
            return setAttribute(VertexSem::Bitangent, data, sizeof(Vec3));
        }

        VertexBuffer &setUVs(uint8_t index, const Vec2 *data) {
            VertexSem sem = static_cast<VertexSem>(static_cast<uint8_t>(VertexSem::UV0) + index);
            return setAttribute(sem, data, sizeof(Vec2));
        }

        VertexBuffer &setUVs(uint8_t index, const float *data) {
            VertexSem sem = static_cast<VertexSem>(static_cast<uint8_t>(VertexSem::UV0) + index);
            return setAttribute(sem, data, 2 * sizeof(float));
        }

        VertexBuffer &setColors(uint8_t index, const Vec4 *data) {
            VertexSem sem = static_cast<VertexSem>(static_cast<uint8_t>(VertexSem::Color0) + index);
            return setAttribute(sem, data, sizeof(Vec4));
        }

        VertexBuffer &setColors(uint8_t index, const uint8_t *data) {
            VertexSem sem = static_cast<VertexSem>(static_cast<uint8_t>(VertexSem::Color0) + index);
            return setAttribute(sem, data, 4);
        }

        VertexBuffer &setJoints(uint8_t index, const uint8_t *data) {
            VertexSem sem = static_cast<VertexSem>(static_cast<uint8_t>(VertexSem::Joints0) + index);
            return setAttribute(sem, data, 4);
        }

        VertexBuffer &setJoints(uint8_t index, const uint16_t *data) {
            VertexSem sem = static_cast<VertexSem>(static_cast<uint8_t>(VertexSem::Joints0) + index);
            return setAttribute(sem, data, 4 * sizeof(uint16_t));
        }

        VertexBuffer &setWeights(uint8_t index, const Vec4 *data) {
            VertexSem sem = static_cast<VertexSem>(static_cast<uint8_t>(VertexSem::Weights0) + index);
            return setAttribute(sem, data, sizeof(Vec4));
        }

        VertexBuffer &setWeights(uint8_t index, const float *data) {
            VertexSem sem = static_cast<VertexSem>(static_cast<uint8_t>(VertexSem::Weights0) + index);
            return setAttribute(sem, data, 4 * sizeof(float));
        }

        VertexBuffer &setCustom(uint8_t index, const void *data, size_t size) {
            VertexSem sem = static_cast<VertexSem>(static_cast<uint8_t>(VertexSem::Custom0) + index);
            return setAttribute(sem, data, size);
        }

        void *map(uint8_t slot = 0) {
            if (slot < 4 && !m_data[slot].empty()) {
                m_state = State::Dirty;
                return m_data[slot].data();
            }
            return nullptr;
        }

        const void *map(uint8_t slot = 0) const {
            if (slot < 4)
                return m_data[slot].data();
            return nullptr;
        }

        void unmap() const {
        }

        const VertexLayout &layout() const { return m_layout; }

        uint32_t vertexCount() const { return m_vertexCount; }

        uint32_t byteSize(uint8_t slot = 0) const {
            if (slot < 4)
                return static_cast<uint32_t>(m_data[slot].size());
            return 0;
        }

        uint32_t totalByteSize() const {
            uint32_t total = 0;
            for (int i = 0; i < 4; ++i)
                total += byteSize(i);
            return total;
        }

        bool empty() const { return m_vertexCount == 0; }

        State state() const { return m_state; }

        void markDirty() { m_state = State::Dirty; }

        void markSynced() { m_state = State::Synced; }

        void releaseCPUData() {
            for (int i = 0; i < 4; ++i) {
                m_data[i].clear();
                m_data[i].shrink_to_fit();
            }
            m_state = State::GPU;
        }

        void resize(uint32_t newVertexCount) {
            m_vertexCount = newVertexCount;
            for (int i = 0; i < 4; ++i) {
                if (m_layout.stride(i) > 0) {
                    m_data[i].resize(static_cast<size_t>(m_layout.stride(i)) * newVertexCount);
                }
            }
            m_state = State::Dirty;
        }

        void clear() {
            for (int i = 0; i < 4; ++i)
                m_data[i].clear();
            m_vertexCount = 0;
            m_state = State::CPU;
        }

        const uint8_t *data(uint8_t slot = 0) const {
            if (slot < 4)
                return m_data[slot].data();
            return nullptr;
        }

        uint8_t *data(uint8_t slot = 0) {
            if (slot < 4)
                return m_data[slot].data();
            return nullptr;
        }

    private:
        VertexBuffer &setAttribute(VertexSem sem, const void *data, size_t attrSize) {
            const VertexAttr *attr = m_layout.find(sem);
            if (!attr)
                return *this;

            uint8_t slot = attr->slot;
            uint32_t stride = m_layout.stride(slot);
            if (stride == 0 || m_data[slot].empty())
                return *this;

            uint8_t *dst = m_data[slot].data() + attr->offset;
            const uint8_t *src = static_cast<const uint8_t *>(data);

            for (uint32_t i = 0; i < m_vertexCount; ++i) {
                std::memcpy(dst + i * stride, src + i * attrSize, attrSize);
            }

            m_state = State::Dirty;
            return *this;
        }

        VertexLayout m_layout;
        std::vector<uint8_t> m_data[4];
        uint32_t m_vertexCount = 0;
        State m_state = State::CPU;
    };

    class IndexBuffer {
    public:
        static IndexBuffer create16(uint32_t indexCount) {
            IndexBuffer ib;
            ib.m_data.resize(indexCount * sizeof(uint16_t));
            ib.m_count = indexCount;
            ib.m_32bit = false;
            return ib;
        }

        static IndexBuffer create32(uint32_t indexCount) {
            IndexBuffer ib;
            ib.m_data.resize(indexCount * sizeof(uint32_t));
            ib.m_count = indexCount;
            ib.m_32bit = true;
            return ib;
        }

        static IndexBuffer create(const uint16_t *data, uint32_t count) {
            IndexBuffer ib = create16(count);
            std::memcpy(ib.m_data.data(), data, count * sizeof(uint16_t));
            return ib;
        }

        static IndexBuffer create(const uint32_t *data, uint32_t count) {
            IndexBuffer ib = create32(count);
            std::memcpy(ib.m_data.data(), data, count * sizeof(uint32_t));
            return ib;
        }

        IndexBuffer() = default;

        IndexBuffer(IndexBuffer &&) noexcept = default;

        IndexBuffer &operator=(IndexBuffer &&) noexcept = default;

        IndexBuffer(const IndexBuffer &) = delete;

        IndexBuffer &operator=(const IndexBuffer &) = delete;

        IndexBuffer &set(const uint16_t *data, uint32_t count) {
            m_32bit = false;
            m_count = count;
            m_data.resize(count * sizeof(uint16_t));
            std::memcpy(m_data.data(), data, count * sizeof(uint16_t));
            return *this;
        }

        IndexBuffer &set(const uint32_t *data, uint32_t count) {
            m_32bit = true;
            m_count = count;
            m_data.resize(count * sizeof(uint32_t));
            std::memcpy(m_data.data(), data, count * sizeof(uint32_t));
            return *this;
        }

        IndexBuffer &setRange(uint32_t offset, const uint16_t *data, uint32_t count) {
            std::memcpy(m_data.data() + offset * sizeof(uint16_t), data, count * sizeof(uint16_t));
            return *this;
        }

        IndexBuffer &setRange(uint32_t offset, const uint32_t *data, uint32_t count) {
            std::memcpy(m_data.data() + offset * sizeof(uint32_t), data, count * sizeof(uint32_t));
            return *this;
        }

        uint32_t indexCount() const { return m_count; }

        uint32_t byteSize() const { return static_cast<uint32_t>(m_data.size()); }

        bool is32bit() const { return m_32bit; }

        const void *data() const { return m_data.data(); }

        void *data() { return m_data.data(); }

        uint32_t get(uint32_t index) const {
            if (m_32bit) {
                return reinterpret_cast<const uint32_t *>(m_data.data())[index];
            }
            return reinterpret_cast<const uint16_t *>(m_data.data())[index];
        }

        void set(uint32_t index, uint32_t value) {
            if (m_32bit) {
                reinterpret_cast<uint32_t *>(m_data.data())[index] = value;
            } else {
                reinterpret_cast<uint16_t *>(m_data.data())[index] = static_cast<uint16_t>(value);
            }
        }

        void resize(uint32_t newIndexCount, bool keepData = true) {
            size_t newSize = m_32bit ? newIndexCount * sizeof(uint32_t) : newIndexCount * sizeof(uint16_t);
            if (keepData) {
                m_data.resize(newSize);
            } else {
                m_data.clear();
                m_data.resize(newSize);
            }
            m_count = newIndexCount;
        }

        void clear() {
            m_data.clear();
            m_count = 0;
        }

    private:
        std::vector<uint8_t> m_data;
        uint32_t m_count = 0;
        bool m_32bit = false;
    };
} // namespace spt3d
