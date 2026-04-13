#pragma once

#include "InstanceData.h"
#include "DrawItem.h"

#include <cstdint>
#include <vector>

namespace spt3d {

class BatchBuilder {
public:
    static constexpr uint32_t kMaxBatches = 256;
    static constexpr uint32_t kMaxInstances = 4096;

    struct BatchResult {
        const Batch*           batches       = nullptr;
        uint32_t               batchCount     = 0;
        const InstanceData3D*  instances3D    = nullptr;
        uint32_t               instanceCount3D = 0;

        bool empty() const { return batchCount == 0; }
    };

    BatchBuilder();
    ~BatchBuilder();

    BatchResult build(const DrawList& drawList, const SortEntry* sorted, uint32_t count);

    BatchResult buildSkinned(MeshHandle mesh, const Material& mat,
                              const Mat4* transforms, uint32_t count);

    void reset();

    const Batch* batches() const { return m_batches.data(); }
    uint32_t batchCount() const { return static_cast<uint32_t>(m_batches.size()); }

    const InstanceData3D* instances3D() const { return m_instances3D.data(); }
    uint32_t instanceCount3D() const { return static_cast<uint32_t>(m_instances3D.size()); }

    uint32_t totalDrawItems() const { return m_totalDrawItems; }
    uint32_t totalBatches() const { return static_cast<uint32_t>(m_batches.size()); }
    uint32_t batchReduction() const {
        if (m_batches.size() >= m_totalDrawItems) return 0;
        return m_totalDrawItems > 0
            ? (m_totalDrawItems - static_cast<uint32_t>(m_batches.size())) * 100 / m_totalDrawItems
            : 0;
    }

private:
    std::vector<Batch> m_batches;
    std::vector<InstanceData3D> m_instances3D;

    uint32_t m_totalDrawItems = 0;

    uint32_t m_currentBatchIdx = UINT32_MAX;
    BatchKey  m_currentKey     = {};

    inline Batch& currentBatch() { return m_batches[m_currentBatchIdx]; }
    inline bool  hasCurrentBatch() const { return m_currentBatchIdx != UINT32_MAX; }

    BatchKey computeBatchKey(const DrawItem& item) const;
    void startNewBatch(const DrawItem& item, uint32_t sortedIndex);
    void addToCurrentBatch(const DrawItem& item);
    void finalizeCurrentBatch();
};

inline BatchKey BatchBuilder::computeBatchKey(const DrawItem& item) const {
    BatchKey key;
    key.meshValue      = static_cast<uint32_t>(item.mesh.Index());
    key.indexOffset    = item.indexOffset;
    key.indexCount     = item.indexCount;
    key.shaderIdx      = static_cast<uint16_t>(item.material.shader.Index());
    key.textureIdx[0]  = static_cast<uint16_t>(item.material.textures[0].Index());
    key.textureIdx[1]  = static_cast<uint16_t>(item.material.textures[1].Index());
    key.textureIdx[2]  = static_cast<uint16_t>(item.material.textures[2].Index());
    key.textureIdx[3]  = static_cast<uint16_t>(item.material.textures[3].Index());
    key.textureIdx[4]  = static_cast<uint16_t>(item.material.textures[4].Index());
    key.textureIdx[5]  = static_cast<uint16_t>(item.material.textures[5].Index());
    key.textureIdx[6]  = static_cast<uint16_t>(item.material.textures[6].Index());
    key.textureIdx[7]  = static_cast<uint16_t>(item.material.textures[7].Index());
    key.blendMode      = static_cast<uint8_t>(item.material.state.blend);
    key.passIndex      = item.material.passIndex;
    return key;
}

} // namespace spt3d
