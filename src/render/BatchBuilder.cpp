#include "BatchBuilder.h"

#include <algorithm>
#include <cstring>

namespace spt3d {

BatchBuilder::BatchBuilder() {
    m_batches.reserve(128);
    m_instances3D.reserve(2048);
}

BatchBuilder::~BatchBuilder() = default;

BatchBuilder::BatchResult BatchBuilder::build(const DrawList& drawList, const SortEntry* sorted, uint32_t count) {
    reset();

    if (count == 0 || !sorted) return {};

    m_currentBatchIdx = UINT32_MAX;

    for (uint32_t i = 0; i < count; ++i) {
        const SortEntry& entry = sorted[i];

        if (entry.key == UINT64_MAX) continue;

        const DrawItem& item = drawList[entry.index];

        if (!item.mesh.Valid()) continue;

        BatchKey key = computeBatchKey(item);

        if (hasCurrentBatch() && m_currentKey.canBatchWith(key)) {
            addToCurrentBatch(item);
        } else {
            if (hasCurrentBatch()) {
                finalizeCurrentBatch();
            }

            startNewBatch(item, i);
            m_currentKey = key;
        }

        m_totalDrawItems++;
    }

    if (hasCurrentBatch()) {
        finalizeCurrentBatch();
    }

    return {
        m_batches.data(),
        static_cast<uint32_t>(m_batches.size()),
        m_instances3D.data(),
        static_cast<uint32_t>(m_instances3D.size()),
    };
}

BatchBuilder::BatchResult BatchBuilder::buildSkinned(MeshHandle mesh, const Material& mat,
                                                     const Mat4* transforms, uint32_t count) {
    reset();

    if (!mesh.Valid() || !transforms || count == 0) return {};

    count = std::min(count, kMaxInstances);

    BatchKey key{};
    key.meshValue      = mesh.Index();
    key.shaderIdx      = static_cast<uint16_t>(mat.shader.Index());
    key.textureIdx[0]  = static_cast<uint16_t>(mat.textures[0].Index());
    key.textureIdx[1]  = static_cast<uint16_t>(mat.textures[1].Index());
    key.textureIdx[2]  = static_cast<uint16_t>(mat.textures[2].Index());
    key.textureIdx[3]  = static_cast<uint16_t>(mat.textures[3].Index());
    key.textureIdx[4]  = static_cast<uint16_t>(mat.textures[4].Index());
    key.textureIdx[5]  = static_cast<uint16_t>(mat.textures[5].Index());
    key.textureIdx[6]  = static_cast<uint16_t>(mat.textures[6].Index());
    key.textureIdx[7]  = static_cast<uint16_t>(mat.textures[7].Index());
    key.blendMode      = static_cast<uint8_t>(mat.state.blend);

    m_batches.resize(1);
    Batch& batch = m_batches[0];
    batch.key             = key;
    batch.instanceOffset   = 0;
    batch.instanceCount   = 0;
    batch.drawItemStart   = 0;
    batch.drawItemCount   = 1;
    batch.flags           = Batch::Is3D | Batch::Skinned;

    m_instances3D.resize(count);
    for (uint32_t i = 0; i < count; ++i) {
        InstanceData3D& inst = m_instances3D[i];
        inst.setTransform(transforms[i]);
        inst.setColor(Vec4(1.0f));
        batch.instanceCount++;
    }

    return {
        m_batches.data(),
        1,
        m_instances3D.data(),
        count,
    };
}

void BatchBuilder::reset() {
    m_batches.clear();
    m_instances3D.clear();
    m_currentBatchIdx = UINT32_MAX;
    m_totalDrawItems = 0;
}

void BatchBuilder::startNewBatch(const DrawItem& item, uint32_t sortedIndex) {
    m_batches.push_back(Batch{});
    m_currentBatchIdx = static_cast<uint32_t>(m_batches.size() - 1);

    Batch& cur = currentBatch();
    cur.key = computeBatchKey(item);
    cur.instanceOffset = static_cast<uint32_t>(m_instances3D.size());
    cur.instanceCount = 0;
    cur.drawItemStart = sortedIndex;
    cur.drawItemCount = 0;
    cur.flags = Batch::Is3D;

    if (item.indexCount > 0) {
        cur.indexOffset = item.indexOffset;
        cur.indexCount  = item.indexCount;
    }

    addToCurrentBatch(item);
}

void BatchBuilder::addToCurrentBatch(const DrawItem& item) {
    if (!hasCurrentBatch()) return;

    Batch& cur = currentBatch();

    InstanceData3D inst;
    inst.setTransform(item.transform);
    inst.setColor(item.material.data.baseColor);

    m_instances3D.push_back(inst);

    cur.instanceCount++;
    cur.drawItemCount++;
}

void BatchBuilder::finalizeCurrentBatch() {
    m_currentBatchIdx = UINT32_MAX;
}

} // namespace spt3d
