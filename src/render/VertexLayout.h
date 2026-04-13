#pragma once

#include "../Types.h"
#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>

namespace spt3d {
    // Vertex semantics: data identifiers that map to GPU attribute locations.
    //
    // Location allocation (WebGL2 guarantees 16 attributes):
    //   Location 0-7:   Standard 3D attributes (Position, Normal, UV0, Color0, Tangent, UV1, Color1, Bitangent)
    //   Location 8-11:  Skinning attributes (Joints0, Joints1, Weights0, Weights1)
    //   Location 12-15: Dynamic reuse zone (instancing, particles, UI - never used simultaneously)
    //
    // Semantic values 0-15 map directly to their location.
    // Semantic values 20+ are aliases that map to the dynamic reuse zone (12-15).
    // Use GetLocationForSemantic() to convert any semantic to its physical location.
    enum class VertexSem : uint8_t {
        // Standard 3D attributes (Location 0-7)
        Position = 0,
        Normal = 1,
        UV0 = 2,
        Color0 = 3,
        Tangent = 4,
        UV1 = 5,
        Color1 = 6,
        Bitangent = 7,
        
        // Skinning attributes (Location 8-11)
        Joints0 = 8,
        Joints1 = 9,
        Weights0 = 10,
        Weights1 = 11,
        
        // Custom attributes (Location 12-15) - direct access
        Custom0 = 12,
        Custom1 = 13,
        Custom2 = 14,
        Custom3 = 15,
        
        // ======== Dynamic Reuse Zone Aliases ========
        // These map to Location 12-15 via GetLocationForSemantic()
        // They share slots with Custom0-3 because they're never used simultaneously.
        
        // 3D Instancing attributes (map to 12-15)
        InstModelCol0 = 20,
        InstModelCol1 = 21,
        InstModelCol2 = 22,
        InstColor     = 23,

        // UI/VG attributes (map to 12-13)
        UIData0 = 40,
        UIData1 = 41,

        Count = 42
    };

    // O(1) mapping from semantic to physical GPU location.
    // Standard attributes (0-15) map directly.
    // Alias semantics (20+) map to the dynamic reuse zone (12-15).
    inline uint8_t GetLocationForSemantic(VertexSem sem) {
        uint8_t s = static_cast<uint8_t>(sem);
        
        // Standard attributes: direct mapping
        if (s <= 15) return s;
        
        // Instancing attributes: 20-23 -> 12-15
        if (s >= 20 && s <= 23) return 12 + (s - 20);

        // UI attributes: 40-41 -> 12-13
        if (s >= 40 && s <= 41) return 12 + (s - 40);
        
        return 0; // Fallback
    }

    enum class VertexType : uint8_t {
        Float = 0,
        Float2 = 1,
        Float3 = 2,
        Float4 = 3,
        UByte = 4,
        UByte2 = 5,
        UByte3 = 6,
        UByte4 = 7,
        UByte4Norm = 8,
        Short = 9,
        Short2 = 10,
        Short4 = 11,
        Short2Norm = 12,
        Short4Norm = 13,
        UInt = 14,
        UInt2 = 15,
        UInt4 = 16,
        Half = 17,
        Half2 = 18,
        Half4 = 19,
        UInt1010102 = 20,
        Count = 21
    };

    inline uint32_t VertexTypeSize(VertexType type) {
        switch (type) {
            case VertexType::Float:
                return 4;
            case VertexType::Float2:
                return 8;
            case VertexType::Float3:
                return 12;
            case VertexType::Float4:
                return 16;
            case VertexType::UByte:
                return 1;
            case VertexType::UByte2:
                return 2;
            case VertexType::UByte3:
                return 3;
            case VertexType::UByte4:
                return 4;
            case VertexType::UByte4Norm:
                return 4;
            case VertexType::Short:
                return 2;
            case VertexType::Short2:
                return 4;
            case VertexType::Short4:
                return 8;
            case VertexType::Short2Norm:
                return 4;
            case VertexType::Short4Norm:
                return 8;
            case VertexType::UInt:
                return 4;
            case VertexType::UInt2:
                return 8;
            case VertexType::UInt4:
                return 16;
            case VertexType::Half:
                return 2;
            case VertexType::Half2:
                return 4;
            case VertexType::Half4:
                return 8;
            case VertexType::UInt1010102:
                return 4;
            default:
                return 0;
        }
    }

    inline uint32_t VertexTypeComponentCount(VertexType type) {
        switch (type) {
            case VertexType::Float:
            case VertexType::UByte:
            case VertexType::Short:
            case VertexType::UInt:
            case VertexType::Half:
                return 1;
            case VertexType::Float2:
            case VertexType::UByte2:
            case VertexType::Short2:
            case VertexType::Short2Norm:
            case VertexType::UInt2:
            case VertexType::Half2:
                return 2;
            case VertexType::Float3:
            case VertexType::UByte3:
                return 3;
            case VertexType::Float4:
            case VertexType::UByte4:
            case VertexType::UByte4Norm:
            case VertexType::Short4:
            case VertexType::Short4Norm:
            case VertexType::UInt4:
            case VertexType::Half4:
            case VertexType::UInt1010102:
                return 4;
            default:
                return 0;
        }
    }

    inline bool VertexTypeIsInteger(VertexType type) {
        switch (type) {
            case VertexType::UByte:
            case VertexType::UByte2:
            case VertexType::UByte3:
            case VertexType::UByte4:
            case VertexType::Short:
            case VertexType::Short2:
            case VertexType::Short4:
            case VertexType::UInt:
            case VertexType::UInt2:
            case VertexType::UInt4:
                return true;
            default:
                return false;
        }
    }

    struct VertexAttr {
        VertexSem semantic;
        VertexType type;
        uint8_t slot = 0;
        uint8_t offset = 0;
    };

    class VertexLayout {
    public:
        class Builder {
        public:
            Builder &add(VertexSem sem, VertexType type, uint8_t slot = 0) {
                VertexAttr attr{sem, type, slot, 0};
                m_attrs.push_back(attr);
                return *this;
            }

            Builder &addPosition(VertexType type = VertexType::Float3) {
                return add(VertexSem::Position, type);
            }

            Builder &addNormal(VertexType type = VertexType::Float3) {
                return add(VertexSem::Normal, type);
            }

            Builder &addTangent(VertexType type = VertexType::Float4) {
                return add(VertexSem::Tangent, type);
            }

            Builder &addBitangent(VertexType type = VertexType::Float3) {
                return add(VertexSem::Bitangent, type);
            }

            Builder &addUV(uint8_t index = 0, VertexType type = VertexType::Float2) {
                VertexSem sem = static_cast<VertexSem>(static_cast<uint8_t>(VertexSem::UV0) + index);
                return add(sem, type);
            }

            Builder &addColor(uint8_t index = 0, VertexType type = VertexType::Float4) {
                VertexSem sem = static_cast<VertexSem>(static_cast<uint8_t>(VertexSem::Color0) + index);
                return add(sem, type);
            }

            Builder &addJoints(uint8_t index = 0, VertexType type = VertexType::UByte4) {
                VertexSem sem = static_cast<VertexSem>(static_cast<uint8_t>(VertexSem::Joints0) + index);
                return add(sem, type);
            }

            Builder &addWeights(uint8_t index = 0, VertexType type = VertexType::Float4) {
                VertexSem sem = static_cast<VertexSem>(static_cast<uint8_t>(VertexSem::Weights0) + index);
                return add(sem, type);
            }

            Builder &addCustom(uint8_t index, VertexType type) {
                VertexSem sem = static_cast<VertexSem>(static_cast<uint8_t>(VertexSem::Custom0) + index);
                return add(sem, type);
            }

            Builder &setOffset(VertexSem sem, uint8_t offset) {
                for (auto &attr: m_attrs) {
                    if (attr.semantic == sem) {
                        attr.offset = offset;
                        break;
                    }
                }
                return *this;
            }

            VertexLayout build();

            VertexLayout buildPreserveOffset();

        private:
            std::vector<VertexAttr> m_attrs;
        };

        VertexLayout() = default;

        const VertexAttr *find(VertexSem sem) const {
            for (const auto &attr: m_attrs) {
                if (attr.semantic == sem)
                    return &attr;
            }
            return nullptr;
        }

        bool has(VertexSem sem) const { return find(sem) != nullptr; }

        uint32_t stride(uint8_t slot = 0) const {
            if (slot < 4)
                return m_stride[slot];
            return 0;
        }

        uint32_t attributeCount() const { return static_cast<uint32_t>(m_attrs.size()); }

        const VertexAttr *attributes() const { return m_attrs.data(); }

        uint32_t slotMask() const { return m_slotMask; }

        bool operator==(const VertexLayout &other) const {
            if (m_attrs.size() != other.m_attrs.size())
                return false;
            for (size_t i = 0; i < m_attrs.size(); ++i) {
                if (m_attrs[i].semantic != other.m_attrs[i].semantic ||
                    m_attrs[i].type != other.m_attrs[i].type || m_attrs[i].slot != other.m_attrs[i].slot) {
                    return false;
                }
            }
            return true;
        }

        bool operator!=(const VertexLayout &other) const { return !(*this == other); }

        size_t hash() const {
            size_t h = 0;
            for (const auto &attr: m_attrs) {
                h ^= std::hash<uint8_t>{}(static_cast<uint8_t>(attr.semantic));
                h ^= std::hash<uint8_t>{}(static_cast<uint8_t>(attr.type)) << 1;
                h ^= std::hash<uint8_t>{}(attr.slot) << 2;
            }
            return h;
        }

        static VertexLayout StaticMesh() {
            return Builder().addPosition().addNormal().addUV(0).addColor(0).build();
        }

        static VertexLayout StaticMeshFull() {
            return Builder().addPosition().addNormal().addTangent().addUV(0).addColor(0).build();
        }

        static VertexLayout SkinnedMesh() {
            return Builder()
                    .addPosition()
                    .addNormal()
                    .addUV(0)
                    .addColor(0)
                    .addJoints(0)
                    .addWeights(0)
                    .build();
        }

        static VertexLayout SkinnedMeshFull() {
            return Builder()
                    .addPosition()
                    .addNormal()
                    .addTangent()
                    .addUV(0)
                    .addColor(0)
                    .addJoints(0)
                    .addWeights(0)
                    .build();
        }

        static VertexLayout UI() { return Builder().addPosition().addUV(0).addColor(0).build(); }

        static VertexLayout Debug() { return Builder().addPosition().addColor(0).build(); }

        static VertexLayout Shadow() { return Builder().addPosition().build(); }

    private:
        std::vector<VertexAttr> m_attrs;
        uint32_t m_stride[4] = {};
        uint32_t m_slotMask = 0;

        friend class Builder;
    };

    inline VertexLayout VertexLayout::Builder::build() {
        VertexLayout layout;
        layout.m_attrs = std::move(m_attrs);

        uint32_t offsets[4] = {0, 0, 0, 0};

        for (auto &attr: layout.m_attrs) {
            uint8_t slot = attr.slot;
            if (slot < 4) {
                attr.offset = static_cast<uint8_t>(offsets[slot]);
                offsets[slot] += VertexTypeSize(attr.type);
                layout.m_slotMask |= (1 << slot);
            }
        }

        for (int i = 0; i < 4; ++i) {
            layout.m_stride[i] = offsets[i];
        }

        return layout;
    }

    inline VertexLayout VertexLayout::Builder::buildPreserveOffset() {
        VertexLayout layout;
        layout.m_attrs = std::move(m_attrs);

        uint32_t maxOffset[4] = {0, 0, 0, 0};

        for (const auto &attr: layout.m_attrs) {
            uint8_t slot = attr.slot;
            if (slot < 4) {
                uint32_t end = attr.offset + VertexTypeSize(attr.type);
                if (end > maxOffset[slot]) {
                    maxOffset[slot] = end;
                }
                layout.m_slotMask |= (1 << slot);
            }
        }

        for (int i = 0; i < 4; ++i) {
            layout.m_stride[i] = maxOffset[i];
        }

        return layout;
    }
} // namespace spt3d
