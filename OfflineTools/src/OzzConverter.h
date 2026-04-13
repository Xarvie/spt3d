#pragma once

#include <string>
#include <vector>
#include <cstdint>

struct aiScene;
struct aiNode;

namespace ozz::animation {
class Skeleton;
class Animation;
}

namespace spt3d {
namespace tools {

struct ImportedBone;
struct ImportedSkeleton;
struct ImportedAnimation;

class OzzConverter {
public:
    OzzConverter();
    ~OzzConverter();
    
    bool convertSkeleton(const ImportedSkeleton& input, 
                         const std::string& outputPath);
    
    bool convertAnimation(const ImportedAnimation& input,
                          const ImportedSkeleton& skeleton,
                          const std::string& outputPath);
    
    bool convertSkeletonFromAssimp(const struct aiScene* scene,
                                   const std::string& outputPath);
    
    bool convertAnimationFromAssimp(const struct aiScene* scene,
                                    const struct aiScene* skeletonScene,
                                    const std::string& skeletonPath,
                                    const std::string& outputDir,
                                    const std::string& baseName);
    
    const std::string& lastError() const { return m_lastError; }

private:
    bool buildSkeletonHierarchy(const aiNode* node, 
                                int parentIndex,
                                std::vector<ImportedBone>& bones);
    
    std::string m_lastError;
};

}
}
