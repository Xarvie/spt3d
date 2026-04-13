#pragma once

#include "AssetImporter.h"
#include <string>
#include <map>

namespace spt3d {
namespace tools {

class AssetExporter {
public:
    AssetExporter();
    ~AssetExporter();
    
    bool exportMesh(const ImportedMesh& mesh, const std::string& outputPath);
    bool exportSkeleton(const ImportedSkeleton& skeleton, const std::string& outputPath);
    bool exportAnimation(const ImportedAnimation& animation,
                        const ImportedSkeleton& skeleton,
                        const std::string& outputPath);
    bool exportScene(const ImportedScene& scene, const std::string& outputDir, const std::string& baseName);
    bool exportManifest(const ImportedScene& scene, const std::string& outputDir, const std::string& baseName);
    
    void setVerbose(bool verbose) { m_verbose = verbose; }
    const std::string& lastError() const { return m_lastError; }
    
private:
    void setError(const std::string& error);
    bool writeToFile(const std::string& path, const std::vector<uint8_t>& data);
    
    std::string m_lastError;
    bool m_verbose = false;
    std::map<std::string, int> m_boneNameToIndex;
};

}
}
