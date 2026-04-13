#pragma once

#include <string>
#include <string_view>
#include <vector>
#include <memory>
#include <functional>

#include "Types.h"
#include "render/VertexLayout.h"
#include "resource/MeshData.h"

struct aiScene;

namespace spt3d {
namespace tools {

struct ImportedMesh {
    std::string name;
    std::vector<uint8_t> vertexData;
    std::vector<uint8_t> indexData;
    VertexLayout layout;
    uint32_t vertexCount = 0;
    uint32_t indexCount = 0;
    bool use32bitIndices = false;
    
    struct SubMesh {
        uint32_t indexStart = 0;
        uint32_t indexCount = 0;
        int32_t materialIndex = -1;
    };
    std::vector<SubMesh> submeshes;
    
    Vec3 boundsMin{0, 0, 0};
    Vec3 boundsMax{0, 0, 0};
    
    int skeletonIndex = -1;
    std::vector<Mat4> boneOffsets;
    std::vector<uint16_t> boneRemap;
    
    MeshData toMeshData() const;
};

struct ImportedMaterial {
    std::string name;

    Vec4 baseColor{1, 1, 1, 1};
    Vec3 emissive{0, 0, 0};
    float metallic = 1.0f;
    float roughness = 1.0f;
    float normalScale = 1.0f;
    float occlusionStrength = 1.0f;
    float alphaCutoff = 0.5f;

    std::string albedoTexture;
    std::string normalTexture;
    std::string metallicRoughnessTexture;
    std::string occlusionTexture;
    std::string emissiveTexture;

    enum Flags : uint16_t {
        None = 0,
        DoubleSided = 1 << 0,
        AlphaTest = 1 << 1,
        AlphaBlend = 1 << 2,
        Unlit = 1 << 3
    };
    uint16_t flags = 0;

    enum class AlphaMode { Opaque, Mask, Blend };
    AlphaMode alphaMode = AlphaMode::Opaque;
};

struct ImportedBone {
    std::string name;
    int parentIndex = -1;
    Mat4 offsetMatrix;
    
    // Local transform relative to parent joint
    // These are extracted from Assimp's aiNode::mTransformation
    // IMPORTANT: Used for OZZ skeleton rest pose
    Vec3 localPosition{0, 0, 0};
    
    // Quaternion format: (w, x, y, z) - GLM convention
    // IMPORTANT: GLM::quat constructor takes (w, x, y, z), NOT (x, y, z, w)
    // Assimp stores (x, y, z, w), so conversion is needed
    Quat localRotation{1, 0, 0, 0};
    
    Vec3 localScale{1, 1, 1};
};

struct ImportedSkeleton {
    std::string name;
    std::vector<ImportedBone> bones;
};

struct ImportedAnimationChannel {
    std::string boneName;
    enum Path { Translation, Rotation, Scale } path;
    std::vector<float> times;
    std::vector<Vec3> positions;
    std::vector<Quat> rotations;
    std::vector<Vec3> scales;
};

struct ImportedAnimation {
    std::string name;
    float duration = 0.0f;
    float ticksPerSecond = 24.0f;
    std::vector<ImportedAnimationChannel> channels;
};

struct EmbeddedTexture {
    std::string name;
    std::vector<uint8_t> data;
    uint32_t width = 0;
    uint32_t height = 0;
    bool isCompressed = false;
};

struct SceneNode {
    std::string name;
    int meshIndex = -1;
    int materialIndex = -1;

    Vec3 translation{0, 0, 0};
    Quat rotation{1, 0, 0, 0};
    Vec3 scale{1, 1, 1};

    std::vector<int> children;
};

struct ImportedScene {
    std::vector<ImportedMesh> meshes;
    std::vector<ImportedMaterial> materials;
    std::vector<ImportedSkeleton> skeletons;
    std::vector<ImportedAnimation> animations;
    std::vector<EmbeddedTexture> embeddedTextures;
    std::vector<SceneNode> nodes;

    std::string sourcePath;
    std::string sourceFormat;
    
    void clear() {
        meshes.clear();
        materials.clear();
        skeletons.clear();
        animations.clear();
        embeddedTextures.clear();
        nodes.clear();
        sourcePath.clear();
        sourceFormat.clear();
    }
    
    size_t totalMemory() const {
        size_t total = 0;
        for (const auto& m : meshes) {
            total += m.vertexData.size() + m.indexData.size();
        }
        return total;
    }
};

class AssetImporter {
public:
    using ProgressCallback = std::function<void(float progress, const char* stage)>;
    
    AssetImporter();
    ~AssetImporter();
    
    bool import(std::string_view inputPath, ImportedScene& output);
    
    void setProgressCallback(ProgressCallback callback) { m_progressCallback = std::move(callback); }
    void setScaleFactor(float scale) { m_scaleFactor = scale; }
    void setFlipUVs(bool flip) { m_flipUVs = flip; }
    void setCalculateTangents(bool calc) { m_calculateTangents = calc; }
    
    const std::string& lastError() const { return m_lastError; }
    
    static bool isSupportedFormat(std::string_view ext);
    static std::vector<std::string> getSupportedFormats();

private:
    bool processMeshes(const aiScene* scene, ImportedScene& output);
    bool processMaterials(const aiScene* scene, ImportedScene& output);
    bool processSkeletons(const aiScene* scene, ImportedScene& output);
    bool processAnimations(const aiScene* scene, ImportedScene& output);
    bool processEmbeddedTextures(const aiScene* scene, ImportedScene& output);
    bool processNodes(const aiScene* scene, ImportedScene& output);
    
    void reportProgress(float progress, const char* stage);
    void setError(const std::string& error);
    
    ProgressCallback m_progressCallback;
    std::string m_lastError;
    float m_scaleFactor = 1.0f;
    bool m_flipUVs = true;
    bool m_calculateTangents = true;
    
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

}
}
