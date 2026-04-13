#include "ModelPack.h"
#include "AssetImporter.h"

#include <fstream>
#include <cstring>
#include <iostream>

namespace spt3d {
namespace tools {

namespace {
    constexpr uint32_t MAGIC_MESH = 0x48534D53;
    constexpr uint32_t MAGIC_SKELETON = 0x4C454B53;
    constexpr uint32_t MAGIC_ANIMATION = 0x4D494E41;
    constexpr uint32_t CURRENT_VERSION = 1;
}

ModelPackWriter::ModelPackWriter() = default;
ModelPackWriter::~ModelPackWriter() = default;

void ModelPackWriter::setError(const std::string& error) {
    m_lastError = error;
}

bool ModelPackWriter::write(const ImportedScene& scene, const std::string& outputPath) {
    std::string stringTable;
    auto addString = [&](const std::string& s) -> uint32_t {
        uint32_t offset = static_cast<uint32_t>(stringTable.size());
        stringTable += s;
        stringTable += '\0';
        return offset;
    };
    
    std::vector<ModelPackEntry> meshEntries(scene.meshes.size());
    std::vector<ModelPackEntry> materialEntries(scene.materials.size());
    std::vector<ModelPackEntry> skeletonEntries(scene.skeletons.size());
    std::vector<ModelPackEntry> animationEntries(scene.animations.size());
    
    for (size_t i = 0; i < scene.meshes.size(); ++i) {
        meshEntries[i].nameOffset = addString(scene.meshes[i].name);
    }
    for (size_t i = 0; i < scene.materials.size(); ++i) {
        materialEntries[i].nameOffset = addString(scene.materials[i].name);
    }
    for (size_t i = 0; i < scene.skeletons.size(); ++i) {
        skeletonEntries[i].nameOffset = addString(scene.skeletons[i].name);
    }
    for (size_t i = 0; i < scene.animations.size(); ++i) {
        animationEntries[i].nameOffset = addString(scene.animations[i].name);
    }
    
    std::vector<std::vector<uint8_t>> meshDataList(scene.meshes.size());
    std::vector<std::vector<uint8_t>> skeletonDataList(scene.skeletons.size());
    std::vector<std::vector<uint8_t>> animationDataList(scene.animations.size());
    
    for (size_t i = 0; i < scene.meshes.size(); ++i) {
        const auto& mesh = scene.meshes[i];
        auto& data = meshDataList[i];
        
        size_t totalSize = mesh.vertexData.size() + mesh.indexData.size() +
                          mesh.submeshes.size() * 28 +
                          mesh.boneOffsets.size() * 64 + 256;
        data.resize(totalSize);
        
        size_t offset = 0;
        
        uint32_t magic = MAGIC_MESH;
        uint32_t version = CURRENT_VERSION;
        std::memcpy(data.data() + offset, &magic, 4); offset += 4;
        std::memcpy(data.data() + offset, &version, 4); offset += 4;
        offset += 8;
        
        uint32_t vertexCount = mesh.vertexCount;
        uint32_t indexCount = mesh.indexCount;
        uint32_t submeshCount = static_cast<uint32_t>(mesh.submeshes.size());
        uint32_t boneCount = static_cast<uint32_t>(mesh.boneOffsets.size());
        
        std::memcpy(data.data() + offset, &vertexCount, 4); offset += 4;
        std::memcpy(data.data() + offset, &indexCount, 4); offset += 4;
        std::memcpy(data.data() + offset, &submeshCount, 4); offset += 4;
        std::memcpy(data.data() + offset, &boneCount, 4); offset += 4;
        
        std::memcpy(data.data() + offset, &mesh.boundsMin, 12); offset += 12;
        std::memcpy(data.data() + offset, &mesh.boundsMax, 12); offset += 12;
        offset += 8;
        
        std::memcpy(data.data() + offset, mesh.vertexData.data(), mesh.vertexData.size());
        offset += mesh.vertexData.size();
        
        std::memcpy(data.data() + offset, mesh.indexData.data(), mesh.indexData.size());
        offset += mesh.indexData.size();
        
        for (const auto& sub : mesh.submeshes) {
            std::memcpy(data.data() + offset, &sub, sizeof(sub));
            offset += sizeof(sub);
        }
        
        for (const auto& boneOffset : mesh.boneOffsets) {
            std::memcpy(data.data() + offset, &boneOffset, sizeof(Mat4));
            offset += sizeof(Mat4);
        }
        
        data.resize(offset);
        meshEntries[i].size = static_cast<uint32_t>(offset);
    }
    
    for (size_t i = 0; i < scene.skeletons.size(); ++i) {
        const auto& skel = scene.skeletons[i];
        auto& data = skeletonDataList[i];
        
        std::string nameTable;
        for (const auto& bone : skel.bones) {
            nameTable += bone.name;
            nameTable += '\0';
        }
        
        size_t totalSize = 256 + skel.bones.size() * (4 + 64) + nameTable.size();
        data.resize(totalSize);
        
        size_t offset = 0;
        
        uint32_t magic = MAGIC_SKELETON;
        uint32_t version = CURRENT_VERSION;
        std::memcpy(data.data() + offset, &magic, 4); offset += 4;
        std::memcpy(data.data() + offset, &version, 4); offset += 4;
        offset += 8;
        
        uint32_t boneCount = static_cast<uint32_t>(skel.bones.size());
        uint32_t nameTableSize = static_cast<uint32_t>(nameTable.size());
        std::memcpy(data.data() + offset, &boneCount, 4); offset += 4;
        std::memcpy(data.data() + offset, &nameTableSize, 4); offset += 4;
        offset += 8;
        
        for (const auto& bone : skel.bones) {
            int32_t parent = bone.parentIndex;
            std::memcpy(data.data() + offset, &parent, 4);
            offset += 4;
        }
        
        for (const auto& bone : skel.bones) {
            std::memcpy(data.data() + offset, &bone.offsetMatrix, sizeof(Mat4));
            offset += sizeof(Mat4);
        }
        
        std::memcpy(data.data() + offset, nameTable.data(), nameTable.size());
        offset += nameTable.size();
        
        data.resize(offset);
        skeletonEntries[i].size = static_cast<uint32_t>(offset);
    }
    
    for (size_t i = 0; i < scene.animations.size(); ++i) {
        const auto& anim = scene.animations[i];
        auto& data = animationDataList[i];
        
        std::string nameTable;
        for (const auto& channel : anim.channels) {
            nameTable += channel.boneName;
            nameTable += '\0';
        }
        
        size_t channelDataSize = 0;
        for (const auto& channel : anim.channels) {
            size_t keyCount = channel.times.size();
            channelDataSize += 8;
            channelDataSize += keyCount * sizeof(float);
            if (channel.path == ImportedAnimationChannel::Rotation) {
                channelDataSize += keyCount * sizeof(Quat);
            } else {
                channelDataSize += keyCount * sizeof(Vec3);
            }
        }
        
        size_t totalSize = 32 + nameTable.size() + channelDataSize;
        data.resize(totalSize);
        
        size_t offset = 0;
        
        uint32_t magic = MAGIC_ANIMATION;
        uint32_t version = CURRENT_VERSION;
        std::memcpy(data.data() + offset, &magic, 4); offset += 4;
        std::memcpy(data.data() + offset, &version, 4); offset += 4;
        offset += 8;
        
        uint32_t channelCount = static_cast<uint32_t>(anim.channels.size());
        uint32_t nameTableSize = static_cast<uint32_t>(nameTable.size());
        float duration = anim.duration;
        float ticksPerSecond = anim.ticksPerSecond;
        
        std::memcpy(data.data() + offset, &channelCount, 4); offset += 4;
        std::memcpy(data.data() + offset, &nameTableSize, 4); offset += 4;
        std::memcpy(data.data() + offset, &duration, 4); offset += 4;
        std::memcpy(data.data() + offset, &ticksPerSecond, 4); offset += 4;
        
        std::memcpy(data.data() + offset, nameTable.data(), nameTable.size());
        offset += nameTable.size();
        
        for (const auto& channel : anim.channels) {
            uint32_t keyCount = static_cast<uint32_t>(channel.times.size());
            uint32_t pathType = static_cast<uint32_t>(channel.path);
            
            std::memcpy(data.data() + offset, &keyCount, 4); offset += 4;
            std::memcpy(data.data() + offset, &pathType, 4); offset += 4;
            
            if (keyCount > 0 && !channel.times.empty()) {
                std::memcpy(data.data() + offset, channel.times.data(), keyCount * sizeof(float));
                offset += keyCount * sizeof(float);
            }
            
            if (channel.path == ImportedAnimationChannel::Rotation && !channel.rotations.empty()) {
                std::memcpy(data.data() + offset, channel.rotations.data(), keyCount * sizeof(Quat));
                offset += keyCount * sizeof(Quat);
            } else if (!channel.positions.empty()) {
                std::memcpy(data.data() + offset, channel.positions.data(), keyCount * sizeof(Vec3));
                offset += keyCount * sizeof(Vec3);
            } else if (!channel.scales.empty()) {
                std::memcpy(data.data() + offset, channel.scales.data(), keyCount * sizeof(Vec3));
                offset += keyCount * sizeof(Vec3);
            }
        }
        
        data.resize(offset);
        animationEntries[i].size = static_cast<uint32_t>(offset);
    }
    
    ModelPackHeader header;
    header.numMeshes = static_cast<uint32_t>(scene.meshes.size());
    header.numMaterials = static_cast<uint32_t>(scene.materials.size());
    header.numSkeletons = static_cast<uint32_t>(scene.skeletons.size());
    header.numAnimations = static_cast<uint32_t>(scene.animations.size());
    
    size_t totalSize = sizeof(ModelPackHeader);
    totalSize += meshEntries.size() * sizeof(ModelPackEntry);
    totalSize += materialEntries.size() * sizeof(ModelPackEntry);
    totalSize += skeletonEntries.size() * sizeof(ModelPackEntry);
    totalSize += animationEntries.size() * sizeof(ModelPackEntry);
    totalSize += stringTable.size();
    
    size_t dataStartOffset = totalSize;
    
    uint32_t currentOffset = 0;
    for (size_t i = 0; i < meshDataList.size(); ++i) {
        meshEntries[i].offset = currentOffset;
        currentOffset += static_cast<uint32_t>(meshDataList[i].size());
    }
    for (size_t i = 0; i < skeletonDataList.size(); ++i) {
        skeletonEntries[i].offset = currentOffset;
        currentOffset += static_cast<uint32_t>(skeletonDataList[i].size());
    }
    for (size_t i = 0; i < animationDataList.size(); ++i) {
        animationEntries[i].offset = currentOffset;
        currentOffset += static_cast<uint32_t>(animationDataList[i].size());
    }
    
    size_t dataOffset = dataStartOffset;
    for (const auto& d : meshDataList) dataOffset += d.size();
    for (const auto& d : skeletonDataList) dataOffset += d.size();
    for (const auto& d : animationDataList) dataOffset += d.size();
    
    totalSize = dataOffset;
    
    std::vector<uint8_t> buffer(totalSize);
    size_t offset = 0;
    
    std::memcpy(buffer.data() + offset, &header, sizeof(header));
    offset += sizeof(header);
    
    if (!meshEntries.empty()) {
        std::memcpy(buffer.data() + offset, meshEntries.data(), meshEntries.size() * sizeof(ModelPackEntry));
        offset += meshEntries.size() * sizeof(ModelPackEntry);
    }
    
    if (!materialEntries.empty()) {
        std::memcpy(buffer.data() + offset, materialEntries.data(), materialEntries.size() * sizeof(ModelPackEntry));
        offset += materialEntries.size() * sizeof(ModelPackEntry);
    }
    
    if (!skeletonEntries.empty()) {
        std::memcpy(buffer.data() + offset, skeletonEntries.data(), skeletonEntries.size() * sizeof(ModelPackEntry));
        offset += skeletonEntries.size() * sizeof(ModelPackEntry);
    }
    
    if (!animationEntries.empty()) {
        std::memcpy(buffer.data() + offset, animationEntries.data(), animationEntries.size() * sizeof(ModelPackEntry));
        offset += animationEntries.size() * sizeof(ModelPackEntry);
    }
    
    if (!stringTable.empty()) {
        std::memcpy(buffer.data() + offset, stringTable.data(), stringTable.size());
        offset += stringTable.size();
    }
    
    for (const auto& d : meshDataList) {
        if (!d.empty()) {
            std::memcpy(buffer.data() + offset, d.data(), d.size());
            offset += d.size();
        }
    }
    
    for (const auto& d : skeletonDataList) {
        if (!d.empty()) {
            std::memcpy(buffer.data() + offset, d.data(), d.size());
            offset += d.size();
        }
    }
    
    for (const auto& d : animationDataList) {
        if (!d.empty()) {
            std::memcpy(buffer.data() + offset, d.data(), d.size());
            offset += d.size();
        }
    }
    
    std::ofstream file(outputPath, std::ios::binary);
    if (!file) {
        setError("Failed to open file for writing: " + outputPath);
        return false;
    }
    
    file.write(reinterpret_cast<const char*>(buffer.data()), buffer.size());
    
    if (m_verbose) {
        std::cout << "[ModelPack] Written: " << outputPath << "\n";
        std::cout << "  Meshes: " << header.numMeshes << "\n";
        std::cout << "  Materials: " << header.numMaterials << "\n";
        std::cout << "  Skeletons: " << header.numSkeletons << "\n";
        std::cout << "  Animations: " << header.numAnimations << "\n";
        std::cout << "  Total size: " << (totalSize / 1024) << " KB\n";
    }
    
    return true;
}

ModelPackReader::ModelPackReader() = default;
ModelPackReader::~ModelPackReader() {
    close();
}

bool ModelPackReader::open(const std::string& path) {
    m_path = path;
    
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        m_lastError = "Failed to open file: " + path;
        return false;
    }
    
    m_size = file.tellg();
    file.seekg(0);
    
    m_data = new uint8_t[m_size];
    file.read(reinterpret_cast<char*>(m_data), m_size);
    
    if (m_size < sizeof(ModelPackHeader)) {
        m_lastError = "File too small";
        close();
        return false;
    }
    
    std::memcpy(&m_header, m_data, sizeof(m_header));
    
    if (m_header.magic != 0x53504B47) {
        m_lastError = "Invalid magic number";
        close();
        return false;
    }
    
    size_t offset = sizeof(ModelPackHeader);
    
    if (m_header.numMeshes > 0) {
        m_meshEntries.resize(m_header.numMeshes);
        std::memcpy(m_meshEntries.data(), m_data + offset, m_header.numMeshes * sizeof(ModelPackEntry));
        offset += m_header.numMeshes * sizeof(ModelPackEntry);
    }
    
    if (m_header.numMaterials > 0) {
        m_materialEntries.resize(m_header.numMaterials);
        std::memcpy(m_materialEntries.data(), m_data + offset, m_header.numMaterials * sizeof(ModelPackEntry));
        offset += m_header.numMaterials * sizeof(ModelPackEntry);
    }
    
    if (m_header.numSkeletons > 0) {
        m_skeletonEntries.resize(m_header.numSkeletons);
        std::memcpy(m_skeletonEntries.data(), m_data + offset, m_header.numSkeletons * sizeof(ModelPackEntry));
        offset += m_header.numSkeletons * sizeof(ModelPackEntry);
    }
    
    if (m_header.numAnimations > 0) {
        m_animationEntries.resize(m_header.numAnimations);
        std::memcpy(m_animationEntries.data(), m_data + offset, m_header.numAnimations * sizeof(ModelPackEntry));
        offset += m_header.numAnimations * sizeof(ModelPackEntry);
    }
    
    size_t stringTableSize = 0;
    size_t totalEntries = m_header.numMeshes + m_header.numMaterials + 
                          m_header.numSkeletons + m_header.numAnimations;
    if (totalEntries > 0) {
        uint32_t maxNameOffset = 0;
        for (const auto& e : m_meshEntries) maxNameOffset = std::max(maxNameOffset, e.nameOffset);
        for (const auto& e : m_materialEntries) maxNameOffset = std::max(maxNameOffset, e.nameOffset);
        for (const auto& e : m_skeletonEntries) maxNameOffset = std::max(maxNameOffset, e.nameOffset);
        for (const auto& e : m_animationEntries) maxNameOffset = std::max(maxNameOffset, e.nameOffset);
        
        const char* strStart = reinterpret_cast<const char*>(m_data + offset);
        const char* strEnd = strStart;
        while (*strEnd != '\0' || static_cast<size_t>(strEnd - strStart) <= maxNameOffset) {
            ++strEnd;
            if (static_cast<size_t>(strEnd - strStart) > m_size - offset) break;
        }
        stringTableSize = static_cast<size_t>(strEnd - strStart) + 1;
    }
    
    if (stringTableSize > 0 && stringTableSize < m_size - offset) {
        m_stringTable.assign(reinterpret_cast<const char*>(m_data + offset), stringTableSize);
        offset += stringTableSize;
    }
    
    return true;
}

void ModelPackReader::close() {
    delete[] m_data;
    m_data = nullptr;
    m_size = 0;
    m_meshEntries.clear();
    m_materialEntries.clear();
    m_skeletonEntries.clear();
    m_animationEntries.clear();
    m_stringTable.clear();
}

std::string ModelPackReader::readString(uint32_t offset) const {
    if (offset >= m_stringTable.size()) return "";
    return std::string(m_stringTable.data() + offset);
}

std::string ModelPackReader::getMeshName(uint32_t index) const {
    if (index >= m_meshEntries.size()) return "";
    return readString(m_meshEntries[index].nameOffset);
}

std::string ModelPackReader::getMaterialName(uint32_t index) const {
    if (index >= m_materialEntries.size()) return "";
    return readString(m_materialEntries[index].nameOffset);
}

std::string ModelPackReader::getSkeletonName(uint32_t index) const {
    if (index >= m_skeletonEntries.size()) return "";
    return readString(m_skeletonEntries[index].nameOffset);
}

std::string ModelPackReader::getAnimationName(uint32_t index) const {
    if (index >= m_animationEntries.size()) return "";
    return readString(m_animationEntries[index].nameOffset);
}

std::vector<uint8_t> ModelPackReader::getMeshData(uint32_t index) const {
    if (index >= m_meshEntries.size()) return {};
    
    const auto& entry = m_meshEntries[index];
    
    size_t dataStart = sizeof(ModelPackHeader) +
        m_meshEntries.size() * sizeof(ModelPackEntry) +
        m_materialEntries.size() * sizeof(ModelPackEntry) +
        m_skeletonEntries.size() * sizeof(ModelPackEntry) +
        m_animationEntries.size() * sizeof(ModelPackEntry) +
        m_stringTable.size();
    
    if (dataStart + entry.offset + entry.size > m_size) return {};
    
    std::vector<uint8_t> data(entry.size);
    std::memcpy(data.data(), m_data + dataStart + entry.offset, entry.size);
    return data;
}

std::vector<uint8_t> ModelPackReader::getMaterialData(uint32_t index) const {
    return {};
}

std::vector<uint8_t> ModelPackReader::getSkeletonData(uint32_t index) const {
    if (index >= m_skeletonEntries.size()) return {};
    
    const auto& entry = m_skeletonEntries[index];
    
    size_t dataStart = sizeof(ModelPackHeader) +
        m_meshEntries.size() * sizeof(ModelPackEntry) +
        m_materialEntries.size() * sizeof(ModelPackEntry) +
        m_skeletonEntries.size() * sizeof(ModelPackEntry) +
        m_animationEntries.size() * sizeof(ModelPackEntry) +
        m_stringTable.size();
    
    if (dataStart + entry.offset + entry.size > m_size) return {};
    
    std::vector<uint8_t> data(entry.size);
    std::memcpy(data.data(), m_data + dataStart + entry.offset, entry.size);
    return data;
}

std::vector<uint8_t> ModelPackReader::getAnimationData(uint32_t index) const {
    if (index >= m_animationEntries.size()) return {};
    
    const auto& entry = m_animationEntries[index];
    
    size_t dataStart = sizeof(ModelPackHeader) +
        m_meshEntries.size() * sizeof(ModelPackEntry) +
        m_materialEntries.size() * sizeof(ModelPackEntry) +
        m_skeletonEntries.size() * sizeof(ModelPackEntry) +
        m_animationEntries.size() * sizeof(ModelPackEntry) +
        m_stringTable.size();
    
    if (dataStart + entry.offset + entry.size > m_size) return {};
    
    std::vector<uint8_t> data(entry.size);
    std::memcpy(data.data(), m_data + dataStart + entry.offset, entry.size);
    return data;
}

}
}
