// spt3d/src/render/RTPool.cpp — Render Target pool implementation
#include "RTPool.h"
#include "GPUDevice.h"
#include "ShaderDesc.h"

#include <algorithm>
#include <cmath>

namespace spt3d {

void RTPool::init(GPUDevice* gpu) {
    if (!gpu) return;
    shutdown();
    m_gpu = gpu;
}

void RTPool::shutdown() {
    if (!m_gpu) return;

    for (auto& entry : m_pool) {
        if (entry.handle.Valid()) {
            m_gpu->destroyRT(entry.handle);
            entry.handle = kNullRT;
        }
    }
    m_pool.clear();
    m_gpu = nullptr;
}

RTHandle RTPool::acquire(int width, int height, Fmt colorFmt, Fmt depthFmt) {
    if (!m_gpu || width <= 0 || height <= 0) return kNullRT;

    for (auto& entry : m_pool) {
        if (!entry.inUse &&
            entry.width == width &&
            entry.height == height &&
            entry.colorFmt == colorFmt) {
            entry.inUse = true;
            entry.idleFrames = 0;
            return entry.handle;
        }
    }

    RTDesc desc;
    desc.width    = width;
    desc.height   = height;
    desc.colorFmt = colorFmt;
    desc.depthFmt = depthFmt;
    desc.hasColor = true;
    desc.hasDepth = (depthFmt != Fmt::Invalid);

    RTHandle handle = m_gpu->createRT(desc);
    if (!handle.Valid()) {
        return kNullRT;
    }

    PoolEntry entry;
    entry.handle   = handle;
    entry.width    = width;
    entry.height   = height;
    entry.colorFmt = colorFmt;
    entry.inUse    = true;
    entry.idleFrames = 0;
    m_pool.push_back(std::move(entry));

    return handle;
}

RTHandle RTPool::acquireHalf(int fullW, int fullH, Fmt colorFmt, Fmt depthFmt) {
    int halfW = (fullW + 1) / 2;
    int halfH = (fullH + 1) / 2;
    return acquire(halfW, halfH, colorFmt, depthFmt);
}

void RTPool::releaseAll() {
    for (auto& entry : m_pool) {
        entry.inUse = false;
    }
}

void RTPool::gc(int maxIdleFrames) {
    if (!m_gpu) return;

    // Step 1: increment idle counters for unused entries
    for (auto& entry : m_pool) {
        if (!entry.inUse) ++entry.idleFrames;
    }

    // Step 2: destroy and remove entries that exceeded maxIdleFrames
    auto it = std::remove_if(m_pool.begin(), m_pool.end(),
        [this, maxIdleFrames](const PoolEntry& entry) {
            if (entry.inUse) return false;
            if (entry.idleFrames > maxIdleFrames) {
                m_gpu->destroyRT(entry.handle);
                return true;
            }
            return false;
        });

    m_pool.erase(it, m_pool.end());
}

uint32_t RTPool::activeCount() const {
    uint32_t count = 0;
    for (const auto& entry : m_pool) {
        if (entry.inUse) ++count;
    }
    return count;
}

} // namespace spt3d
