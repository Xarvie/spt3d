#include "AssetExporter.h"
#include "resource/MeshData.h"

#include "json.hpp"

#include <ozz/animation/offline/raw_skeleton.h>
#include <ozz/animation/offline/skeleton_builder.h>
#include <ozz/animation/offline/raw_animation.h>
#include <ozz/animation/offline/animation_builder.h>
#include <ozz/animation/runtime/skeleton.h>
#include <ozz/animation/runtime/animation.h>
#include <ozz/base/io/archive.h>
#include <ozz/base/io/stream.h>

#include <fstream>
#include <filesystem>
#include <cstring>
#include <iostream>

namespace spt3d {
namespace tools {

namespace {
    constexpr uint32_t MESH_MAGIC = 0x48534D53;
    constexpr uint32_t SKELETON_MAGIC = 0x4C454B53;
    constexpr uint32_t ANIMATION_MAGIC = 0x4D494E41;
    constexpr uint32_t MESH_VERSION = 2;
    constexpr uint32_t SKELETON_VERSION = 1;
    constexpr uint32_t ANIMATION_VERSION = 1;
}

AssetExporter::AssetExporter() = default;
AssetExporter::~AssetExporter() = default;

void AssetExporter::setError(const std::string& error) {
    m_lastError = error;
}

bool AssetExporter::writeToFile(const std::string& path, const std::vector<uint8_t>& data) {
    std::ofstream file(path, std::ios::binary);
    if (!file) {
        setError("Failed to open file for writing: " + path);
        return false;
    }
    file.write(reinterpret_cast<const char*>(data.data()), data.size());
    return true;
}

bool AssetExporter::exportManifest(const ImportedScene& scene,
                                  const std::string& outputDir,
                                  const std::string& baseName) {
    using json = nlohmann::json;

    auto semToString = [](VertexSem sem) -> const char* {
        switch (sem) {
            case VertexSem::Position:   return "Position";
            case VertexSem::Normal:     return "Normal";
            case VertexSem::UV0:        return "UV0";
            case VertexSem::Color0:     return "Color0";
            case VertexSem::Tangent:    return "Tangent";
            case VertexSem::UV1:        return "UV1";
            case VertexSem::Color1:     return "Color1";
            case VertexSem::Bitangent:  return "Bitangent";
            case VertexSem::Joints0:    return "Joints0";
            case VertexSem::Joints1:    return "Joints1";
            case VertexSem::Weights0:   return "Weights0";
            case VertexSem::Weights1:   return "Weights1";
            default: return "Unknown";
        }
    };

    json manifest;
    manifest["version"] = "1.0";
    manifest["model"] = baseName;
    manifest["source"] = scene.sourceFormat;

    auto vec3ToJson = [](const Vec3& v) -> json {
        return {v.x, v.y, v.z};
    };
    auto quatToJson = [](const Quat& q) -> json {
        return {q.w, q.x, q.y, q.z};
    };

    json nodesJson = json::array();
    for (const auto& node : scene.nodes) {
        json n;
        n["name"] = node.name;
        if (node.meshIndex >= 0) n["mesh"] = node.meshIndex;
        if (node.materialIndex >= 0) n["material"] = node.materialIndex;
        n["transform"] = {
            {"t", vec3ToJson(node.translation)},
            {"r", quatToJson(node.rotation)},
            {"s", vec3ToJson(node.scale)}
        };
        n["children"] = node.children;
        nodesJson.push_back(n);
    }
    manifest["nodes"] = nodesJson;

    json materialsJson = json::array();
    for (const auto& mat : scene.materials) {
        json m;
        m["name"] = mat.name;

        const char* alphaModeStr = "OPAQUE";
        switch (mat.alphaMode) {
            case ImportedMaterial::AlphaMode::Opaque: alphaModeStr = "OPAQUE"; break;
            case ImportedMaterial::AlphaMode::Mask:   alphaModeStr = "MASK";   break;
            case ImportedMaterial::AlphaMode::Blend:  alphaModeStr = "BLEND";  break;
        }
        m["alphaMode"] = alphaModeStr;
        m["doubleSided"] = (mat.flags & ImportedMaterial::DoubleSided) != 0;
        m["alphaCutoff"] = mat.alphaCutoff;
        m["baseColorFactor"] = {mat.baseColor.r, mat.baseColor.g,
                                  mat.baseColor.b, mat.baseColor.a};
        m["metallicFactor"] = mat.metallic;
        m["roughnessFactor"] = mat.roughness;

        json textures;
        textures["albedo"] = mat.albedoTexture.empty() ? nullptr : json(mat.albedoTexture);
        textures["normal"] = mat.normalTexture.empty() ? nullptr : json(mat.normalTexture);
        textures["metallicRoughness"] = mat.metallicRoughnessTexture.empty()
            ? nullptr : json(mat.metallicRoughnessTexture);
        textures["occlusion"] = mat.occlusionTexture.empty() ? nullptr : json(mat.occlusionTexture);
        textures["emissive"] = mat.emissiveTexture.empty() ? nullptr : json(mat.emissiveTexture);
        m["textures"] = textures;

        materialsJson.push_back(m);
    }
    manifest["materials"] = materialsJson;

    json meshesJson = json::array();
    for (size_t i = 0; i < scene.meshes.size(); ++i) {
        const auto& mesh = scene.meshes[i];
        json mj;
        mj["file"] = baseName + "_mesh" + std::to_string(i) + ".mesh.bin";
        mj["material"] = mesh.submeshes.empty() ? -1
            : static_cast<int>(mesh.submeshes[0].materialIndex);
        mj["hasSkinning"] = mesh.skeletonIndex >= 0;
        mj["boneCount"] = static_cast<int>(mesh.boneOffsets.size());
        mj["vertexCount"] = mesh.vertexCount;
        mj["indexCount"] = mesh.indexCount;

        json attrs = json::array();
        for (uint32_t a = 0; a < mesh.layout.attributeCount(); ++a) {
            const VertexAttr* attr = mesh.layout.attributes() + a;
            attrs.push_back(semToString(attr->semantic));
        }
        mj["attributes"] = attrs;

        bool hasTangents = mesh.layout.find(VertexSem::Tangent) != nullptr;
        mj["hasTangents"] = hasTangents;

        meshesJson.push_back(mj);
    }
    manifest["meshes"] = meshesJson;

    json files;
    json meshFiles = json::array();
    for (size_t i = 0; i < scene.meshes.size(); ++i) {
        meshFiles.push_back(baseName + "_mesh" + std::to_string(i) + ".mesh.bin");
    }
    files["meshes"] = meshFiles;

    if (!scene.skeletons.empty()) {
        files["skeleton"] = baseName + "_skel0.skel.bin";
    }

    json animFiles = json::array();
    for (size_t i = 0; i < scene.animations.size(); ++i) {
        animFiles.push_back(baseName + "_anim" + std::to_string(i) + ".anim.bin");
    }
    files["animations"] = animFiles;

    json texFiles = json::array();
    for (const auto& tex : scene.embeddedTextures) {
        texFiles.push_back(tex.name);
    }
    for (const auto& mat : scene.materials) {
        if (!mat.albedoTexture.empty()) texFiles.push_back(mat.albedoTexture);
        if (!mat.normalTexture.empty()) texFiles.push_back(mat.normalTexture);
    }
    files["textures"] = texFiles;
    manifest["files"] = files;

    json metadata;
    uint32_t totalVerts = 0, totalIndices = 0;
    for (const auto& mesh : scene.meshes) {
        totalVerts += mesh.vertexCount;
        totalIndices += mesh.indexCount;
    }
    metadata["totalVertices"] = totalVerts;
    metadata["totalIndices"] = totalIndices;
    metadata["totalTriangles"] = totalIndices / 3;
    if (!scene.skeletons.empty()) {
        metadata["boneCount"] = static_cast<uint32_t>(scene.skeletons[0].bones.size());
    }
    metadata["animationCount"] = scene.animations.size();
    metadata["nodeCount"] = scene.nodes.size();
    manifest["metadata"] = metadata;

    std::string outputPath = outputDir + "/" + baseName + ".manifest.json";
    std::ofstream file(outputPath);
    if (!file.is_open()) {
        setError("Failed to open manifest file: " + outputPath);
        return false;
    }

    file << manifest.dump(2) << std::endl;

    if (m_verbose) {
        std::cout << "[Export] Manifest: " << outputPath << std::endl;
        std::cout << "  Nodes: " << scene.nodes.size()
                  << ", Meshes: " << scene.meshes.size()
                  << ", Materials: " << scene.materials.size()
                  << std::endl;
    }

    return true;
}

bool AssetExporter::exportMesh(const ImportedMesh& mesh, const std::string& outputPath) {
    std::vector<uint8_t> data;
    
    std::cerr << "[AssetExporter] Exporting mesh: " << mesh.name << std::endl;
    std::cerr << "[AssetExporter] Layout attrs: " << mesh.layout.attributeCount() << std::endl;
    for (uint32_t i = 0; i < mesh.layout.attributeCount(); ++i) {
        const VertexAttr* attr = mesh.layout.attributes() + i;
        std::cerr << "  attr[" << i << "]: sem=" << static_cast<int>(attr->semantic) 
                  << " type=" << static_cast<int>(attr->type) 
                  << " offset=" << static_cast<int>(attr->offset) << std::endl;
    }
    
    struct MeshFileHeader {
        uint32_t magic = 0x48534D53;
        uint32_t version = 2;
        uint32_t vertexCount = 0;
        uint32_t indexCount = 0;
        uint32_t submeshCount = 0;
        uint32_t boneCount = 0;
        uint32_t use32bitIndices = 0;
        uint32_t attrCount = 0;
        uint32_t flags = 0;
        float boundsMin[3] = {0, 0, 0};
        float boundsMax[3] = {0, 0, 0};
        uint32_t nameLength = 0;
    };
    
    MeshFileHeader header;
    header.vertexCount = mesh.vertexCount;
    header.indexCount = mesh.indexCount;
    header.submeshCount = static_cast<uint32_t>(mesh.submeshes.size());
    header.boneCount = static_cast<uint32_t>(mesh.boneOffsets.size());
    header.use32bitIndices = mesh.use32bitIndices ? 1 : 0;
    header.attrCount = mesh.layout.attributeCount();
    header.boundsMin[0] = mesh.boundsMin.x;
    header.boundsMin[1] = mesh.boundsMin.y;
    header.boundsMin[2] = mesh.boundsMin.z;
    header.boundsMax[0] = mesh.boundsMax.x;
    header.boundsMax[1] = mesh.boundsMax.y;
    header.boundsMax[2] = mesh.boundsMax.z;
    header.nameLength = static_cast<uint32_t>(mesh.name.size());
    
    const size_t attrDataSize = header.attrCount * sizeof(VertexAttr);
    const size_t vertexDataSize = mesh.vertexData.size();
    const size_t indexDataSize = mesh.indexData.size();
    
    data.resize(sizeof(header) + attrDataSize + vertexDataSize + indexDataSize +
                mesh.submeshes.size() * sizeof(SubMesh) +
                mesh.boneOffsets.size() * sizeof(Mat4) +
                mesh.name.size());
    
    uint8_t* ptr = data.data();
    
    std::memcpy(ptr, &header, sizeof(header));
    ptr += sizeof(header);
    
    std::memcpy(ptr, mesh.layout.attributes(), attrDataSize);
    ptr += attrDataSize;
    
    std::memcpy(ptr, mesh.vertexData.data(), vertexDataSize);
    ptr += vertexDataSize;
    
    std::memcpy(ptr, mesh.indexData.data(), indexDataSize);
    ptr += indexDataSize;
    
    for (const auto& sub : mesh.submeshes) {
        SubMesh outSub;
        outSub.indexOffset = sub.indexStart;
        outSub.indexCount = sub.indexCount;
        outSub.baseVertex = 0;
        outSub.materialIdx = static_cast<uint32_t>(sub.materialIndex);
        std::memcpy(ptr, &outSub, sizeof(SubMesh));
        ptr += sizeof(SubMesh);
    }
    
    for (const auto& boneOffset : mesh.boneOffsets) {
        std::memcpy(ptr, &boneOffset, sizeof(Mat4));
        ptr += sizeof(Mat4);
    }
    
    if (!mesh.name.empty()) {
        std::memcpy(ptr, mesh.name.data(), mesh.name.size());
    }
    
    if (!writeToFile(outputPath, data)) {
        return false;
    }
    
    if (m_verbose) {
        std::cout << "[Export] Mesh: " << outputPath << std::endl;
        std::cout << "  Vertices: " << mesh.vertexCount << std::endl;
        std::cout << "  Indices: " << mesh.indexCount << std::endl;
    }
    
    return true;
}

bool AssetExporter::exportSkeleton(const ImportedSkeleton& skeleton, const std::string& outputPath) {
    if (skeleton.bones.empty()) {
        setError("Empty skeleton");
        return false;
    }
    
    using namespace ozz::animation::offline;
    
    auto findChildren = [&](int parentIdx) -> std::vector<int> {
        std::vector<int> children;
        for (size_t i = 0; i < skeleton.bones.size(); ++i) {
            if (skeleton.bones[i].parentIndex == parentIdx) {
                children.push_back(static_cast<int>(i));
            }
        }
        return children;
    };
    
    std::function<void(int, RawSkeleton::Joint*)> buildJoint;
    buildJoint = [&](int boneIdx, RawSkeleton::Joint* joint) {
        if (boneIdx < 0 || boneIdx >= static_cast<int>(skeleton.bones.size())) return;
        
        const ImportedBone& bone = skeleton.bones[boneIdx];
        joint->name = bone.name;
        
        joint->transform.translation = ozz::math::Float3(bone.localPosition.x, bone.localPosition.y, bone.localPosition.z);
        joint->transform.rotation = ozz::math::Quaternion(bone.localRotation.x, bone.localRotation.y, bone.localRotation.z, bone.localRotation.w);
        joint->transform.scale = ozz::math::Float3(bone.localScale.x, bone.localScale.y, bone.localScale.z);
        
        auto children = findChildren(boneIdx);
        joint->children.resize(children.size());
        
        for (size_t i = 0; i < children.size(); ++i) {
            buildJoint(children[i], &joint->children[i]);
        }
    };
    
    int rootIdx = -1;
    for (size_t i = 0; i < skeleton.bones.size(); ++i) {
        if (skeleton.bones[i].parentIndex == -1) {
            rootIdx = static_cast<int>(i);
            break;
        }
    }
    
    if (rootIdx < 0) {
        setError("No root bone found");
        return false;
    }
    
    RawSkeleton rawSkeleton;
    rawSkeleton.roots.resize(1);
    buildJoint(rootIdx, &rawSkeleton.roots[0]);
    
    SkeletonBuilder builder;
    ozz::unique_ptr<ozz::animation::Skeleton> ozzSkeleton = builder(rawSkeleton);
    
    if (!ozzSkeleton) {
        setError("Failed to build OZZ skeleton");
        return false;
    }
    
    ozz::io::MemoryStream stream;
    ozz::io::OArchive archive(&stream);
    archive << *ozzSkeleton;
    
    const size_t skeletonSize = stream.Size();
    
    size_t nameTableSize = 0;
    for (const auto& bone : skeleton.bones) {
        nameTableSize += bone.name.size() + 1;
    }
    
    const size_t ibmSize = skeleton.bones.size() * sizeof(Mat4);
    const size_t totalSize = 16 + skeletonSize + nameTableSize + ibmSize;
    
    std::vector<uint8_t> data(totalSize);
    uint8_t* ptr = data.data();
    
    uint32_t magic = SKELETON_MAGIC;
    std::memcpy(ptr, &magic, 4); ptr += 4;
    
    uint32_t version = SKELETON_VERSION;
    std::memcpy(ptr, &version, 4); ptr += 4;
    
    uint32_t jointCount = static_cast<uint32_t>(skeleton.bones.size());
    std::memcpy(ptr, &jointCount, 4); ptr += 4;
    
    uint32_t skeletonDataSize = static_cast<uint32_t>(skeletonSize);
    std::memcpy(ptr, &skeletonDataSize, 4); ptr += 4;
    
    stream.Seek(0, ozz::io::Stream::kSet);
    stream.Read(ptr, skeletonSize);
    ptr += skeletonSize;
    
    for (const auto& bone : skeleton.bones) {
        std::memcpy(ptr, bone.name.c_str(), bone.name.size() + 1);
        ptr += bone.name.size() + 1;
    }
    
    for (const auto& bone : skeleton.bones) {
        std::memcpy(ptr, &bone.offsetMatrix, sizeof(Mat4));
        ptr += sizeof(Mat4);
    }
    
    if (!writeToFile(outputPath, data)) {
        return false;
    }
    
    if (m_verbose) {
        std::cout << "[Export] Skeleton: " << outputPath << std::endl;
        std::cout << "  Bones: " << skeleton.bones.size() << std::endl;
    }
    
    return true;
}

bool AssetExporter::exportAnimation(const ImportedAnimation& animation,
                                   const ImportedSkeleton& skeleton,
                                   const std::string& outputPath) {
    if (animation.duration <= 0.f) {
        setError("Invalid animation duration");
        return false;
    }
    
    using namespace ozz::animation::offline;
    
    RawAnimation rawAnim;
    rawAnim.name = animation.name;
    rawAnim.duration = animation.duration;
    
    size_t jointCount = skeleton.bones.size();
    rawAnim.tracks.resize(jointCount);
    
    for (size_t j = 0; j < jointCount; ++j) {
        RawAnimation::JointTrack& track = rawAnim.tracks[j];
        const std::string& boneName = skeleton.bones[j].name;
        
        for (const auto& channel : animation.channels) {
            if (channel.boneName != boneName) continue;
            
            switch (channel.path) {
                case ImportedAnimationChannel::Translation:
                    track.translations.resize(channel.times.size());
                    for (size_t k = 0; k < channel.times.size(); ++k) {
                        track.translations[k].time = channel.times[k];
                        track.translations[k].value = ozz::math::Float3(
                            channel.positions[k].x,
                            channel.positions[k].y,
                            channel.positions[k].z
                        );
                    }
                    break;
                    
                case ImportedAnimationChannel::Rotation:
                    track.rotations.resize(channel.times.size());
                    for (size_t k = 0; k < channel.times.size(); ++k) {
                        track.rotations[k].time = channel.times[k];
                        track.rotations[k].value = ozz::math::Quaternion(
                            channel.rotations[k].x,
                            channel.rotations[k].y,
                            channel.rotations[k].z,
                            channel.rotations[k].w
                        );
                    }
                    break;
                    
                case ImportedAnimationChannel::Scale:
                    track.scales.resize(channel.times.size());
                    for (size_t k = 0; k < channel.times.size(); ++k) {
                        track.scales[k].time = channel.times[k];
                        track.scales[k].value = ozz::math::Float3(
                            channel.scales[k].x,
                            channel.scales[k].y,
                            channel.scales[k].z
                        );
                    }
                    break;
            }
        }
        
        const ImportedBone& bone = skeleton.bones[j];
        if (track.translations.empty()) {
            track.translations.resize(1);
            track.translations[0].time = 0.f;
            track.translations[0].value = ozz::math::Float3(bone.localPosition.x, bone.localPosition.y, bone.localPosition.z);
        }
        if (track.rotations.empty()) {
            track.rotations.resize(1);
            track.rotations[0].time = 0.f;
            track.rotations[0].value = ozz::math::Quaternion(bone.localRotation.x, bone.localRotation.y, bone.localRotation.z, bone.localRotation.w);
        }
        if (track.scales.empty()) {
            track.scales.resize(1);
            track.scales[0].time = 0.f;
            track.scales[0].value = ozz::math::Float3(bone.localScale.x, bone.localScale.y, bone.localScale.z);
        }
    }
    
    AnimationBuilder animBuilder;
    ozz::unique_ptr<ozz::animation::Animation> ozzAnim = animBuilder(rawAnim);
    
    if (!ozzAnim) {
        setError("Failed to build OZZ animation");
        return false;
    }
    
    ozz::io::MemoryStream stream;
    ozz::io::OArchive archive(&stream);
    archive << *ozzAnim;
    
    const size_t animSize = stream.Size();
    const size_t nameSize = animation.name.size() + 1;
    const size_t totalSize = 20 + animSize + nameSize;
    
    std::vector<uint8_t> data(totalSize);
    uint8_t* ptr = data.data();
    
    uint32_t magic = ANIMATION_MAGIC;
    std::memcpy(ptr, &magic, 4); ptr += 4;
    
    uint32_t version = ANIMATION_VERSION;
    std::memcpy(ptr, &version, 4); ptr += 4;
    
    float dur = animation.duration;
    std::memcpy(ptr, &dur, 4); ptr += 4;
    
    uint32_t animDataSize = static_cast<uint32_t>(animSize);
    std::memcpy(ptr, &animDataSize, 4); ptr += 4;
    
    uint32_t nameDataSize = static_cast<uint32_t>(nameSize);
    std::memcpy(ptr, &nameDataSize, 4); ptr += 4;
    
    stream.Seek(0, ozz::io::Stream::kSet);
    stream.Read(ptr, animSize);
    ptr += animSize;
    
    std::memcpy(ptr, animation.name.c_str(), nameSize);
    
    if (!writeToFile(outputPath, data)) {
        return false;
    }
    
    if (m_verbose) {
        std::cout << "[Export] Animation: " << outputPath << std::endl;
        std::cout << "  Name: " << animation.name << std::endl;
        std::cout << "  Duration: " << animation.duration << "s" << std::endl;
        std::cout << "  Channels: " << animation.channels.size() << std::endl;
    }
    
    return true;
}

bool AssetExporter::exportScene(const ImportedScene& scene, const std::string& outputDir, const std::string& baseName) {
    std::filesystem::path dir(outputDir);
    if (!std::filesystem::exists(dir)) {
        std::filesystem::create_directories(dir);
    }
    
    for (size_t i = 0; i < scene.embeddedTextures.size(); ++i) {
        const auto& tex = scene.embeddedTextures[i];
        std::string ext = tex.isCompressed ? ".png" : ".raw";
        std::string path = (dir / (tex.name + ext)).string();
        
        std::ofstream file(path, std::ios::binary);
        if (file) {
            file.write(reinterpret_cast<const char*>(tex.data.data()), tex.data.size());
            if (m_verbose) {
                std::cout << "[Export] Texture: " << path << " (" << tex.data.size() << " bytes)" << std::endl;
            }
        }
    }
    
    for (size_t i = 0; i < scene.skeletons.size(); ++i) {
        std::string path = (dir / (baseName + "_skel" + std::to_string(i) + ".skel.bin")).string();
        if (!exportSkeleton(scene.skeletons[i], path)) {
            return false;
        }
        
        m_boneNameToIndex.clear();
        for (size_t j = 0; j < scene.skeletons[i].bones.size(); ++j) {
            m_boneNameToIndex[scene.skeletons[i].bones[j].name] = static_cast<int>(j);
        }
    }
    
    for (size_t i = 0; i < scene.meshes.size(); ++i) {
        std::string path = (dir / (baseName + "_mesh" + std::to_string(i) + ".mesh.bin")).string();
        if (!exportMesh(scene.meshes[i], path)) {
            return false;
        }
    }
    
    for (size_t i = 0; i < scene.animations.size(); ++i) {
        std::string path = (dir / (baseName + "_anim" + std::to_string(i) + ".anim.bin")).string();
        if (!exportAnimation(scene.animations[i], 
                            scene.skeletons.empty() ? ImportedSkeleton() : scene.skeletons[0],
                            path)) {
            return false;
        }
    }
    
    return true;
}

}
}
