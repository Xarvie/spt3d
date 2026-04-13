#pragma once

#include <string>
#include <vector>
#include <cstdint>

namespace spt3d {
namespace tools {

struct ImportedScene;

struct ModelPackHeader {
    uint32_t magic = 0x53504B47;
    uint32_t version = 1;
    uint32_t flags = 0;
    uint32_t numMeshes = 0;
    uint32_t numMaterials = 0;
    uint32_t numSkeletons = 0;
    uint32_t numAnimations = 0;
    uint32_t reserved[4] = {0};
};

struct ModelPackEntry {
    uint32_t offset = 0;
    uint32_t size = 0;
    uint32_t nameOffset = 0;
    uint32_t flags = 0;
};

class ModelPackWriter {
public:
    ModelPackWriter();
    ~ModelPackWriter();
    
    bool write(const ImportedScene& scene, const std::string& outputPath);
    
    void setVerbose(bool verbose) { m_verbose = verbose; }
    const std::string& lastError() const { return m_lastError; }

private:
    void setError(const std::string& error);
    
    std::string m_lastError;
    bool m_verbose = false;
};

class ModelPackReader {
public:
    ModelPackReader();
    ~ModelPackReader();
    
    bool open(const std::string& path);
    void close();
    
    bool isOpen() const { return m_data != nullptr; }
    
    const ModelPackHeader& header() const { return m_header; }
    
    std::string getMeshName(uint32_t index) const;
    std::string getMaterialName(uint32_t index) const;
    std::string getSkeletonName(uint32_t index) const;
    std::string getAnimationName(uint32_t index) const;
    
    std::vector<uint8_t> getMeshData(uint32_t index) const;
    std::vector<uint8_t> getMaterialData(uint32_t index) const;
    std::vector<uint8_t> getSkeletonData(uint32_t index) const;
    std::vector<uint8_t> getAnimationData(uint32_t index) const;
    
    const std::string& lastError() const { return m_lastError; }

private:
    std::string readString(uint32_t offset) const;
    
    std::string m_lastError;
    std::string m_path;
    ModelPackHeader m_header;
    std::vector<ModelPackEntry> m_meshEntries;
    std::vector<ModelPackEntry> m_materialEntries;
    std::vector<ModelPackEntry> m_skeletonEntries;
    std::vector<ModelPackEntry> m_animationEntries;
    std::string m_stringTable;
    uint8_t* m_data = nullptr;
    size_t m_size = 0;
};

}
}
