#include "AssetImporter.h"

#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <assimp/postprocess.h>
#include <assimp/GltfMaterial.h>

#include <cstring>
#include <algorithm>
#include <cmath>
#include <set>
#include <array>
#include <map>
#include <iostream>

namespace spt3d {
namespace tools {

MeshData ImportedMesh::toMeshData() const {
    MeshData data;
    data.name = name;
    
    data.vertices = VertexBuffer::create(layout, vertexCount);
    std::memcpy(data.vertices.data(0), vertexData.data(), vertexData.size());
    
    if (indexCount > 0) {
        if (use32bitIndices) {
            data.indices = IndexBuffer::create32(indexCount);
            std::memcpy(data.indices.data(), indexData.data(), indexData.size());
        } else {
            data.indices = IndexBuffer::create16(indexCount);
            std::memcpy(data.indices.data(), indexData.data(), indexData.size());
        }
    }
    
    for (const auto& sm : submeshes) {
        spt3d::SubMesh outSm;
        outSm.indexOffset = sm.indexStart;
        outSm.indexCount = sm.indexCount;
        outSm.baseVertex = 0;
        outSm.materialIdx = static_cast<uint32_t>(std::max(0, sm.materialIndex));
        data.submeshes.push_back(outSm);
    }
    
    data.bounds.min = boundsMin;
    data.bounds.max = boundsMax;
    
    if (skeletonIndex >= 0) {
        data.inverseBindPoses = boneOffsets;
    }
    
    return data;
}

struct AssetImporter::Impl {
    Assimp::Importer importer;
};

AssetImporter::AssetImporter() : m_impl(std::make_unique<Impl>()) {}
AssetImporter::~AssetImporter() = default;

void AssetImporter::reportProgress(float progress, const char* stage) {
    if (m_progressCallback) {
        m_progressCallback(progress, stage);
    }
}

void AssetImporter::setError(const std::string& error) {
    m_lastError = error;
}

bool AssetImporter::isSupportedFormat(std::string_view ext) {
    static const std::set<std::string> supported = {
        "gltf", "glb", "fbx", "obj", "dae", "3ds", "blend", "ply", "stl", "dxf"
    };
    
    std::string lower;
    for (char c : ext) {
        if (c != '.') lower += static_cast<char>(std::tolower(c));
    }
    
    return supported.count(lower) > 0;
}

std::vector<std::string> AssetImporter::getSupportedFormats() {
    return {"gltf", "glb", "fbx", "obj", "dae", "3ds", "blend", "ply", "stl"};
}

bool AssetImporter::import(std::string_view inputPath, ImportedScene& output) {
    output.clear();
    m_lastError.clear();
    
    reportProgress(0.0f, "Loading file");
    
    // Assimp post-processing flags
    // - aiProcess_Triangulate: Convert all polygons to triangles
    // - aiProcess_GenNormals: Generate normals if not present
    // - aiProcess_CalcTangentSpace: Calculate tangents/bitangents for normal mapping
    // NOTE: We do NOT use aiProcess_FlipUVs here because we manually flip UV
    // in processMeshes. Using both would cancel each other out.
    // NOTE: We do NOT use aiProcess_PreTransformVertices because it bakes node
    // transforms (including translations) into vertices, which breaks models that
    // have position offsets in their node transforms (like the grass model).
    // Instead, apply rotations in application code if needed.
    unsigned int flags = aiProcess_Triangulate |
                         aiProcess_GenNormals |
                         aiProcess_CalcTangentSpace |
                         aiProcess_JoinIdenticalVertices |
                         aiProcess_OptimizeMeshes |
                         aiProcess_SortByPType;
    
    if (m_calculateTangents) {
        flags |= aiProcess_CalcTangentSpace;
    }
    
    const aiScene* scene = m_impl->importer.ReadFile(
        std::string(inputPath), flags);
    
    if (!scene) {
        setError(m_impl->importer.GetErrorString());
        return false;
    }
    
    size_t lastDot = inputPath.find_last_of('.');
    if (lastDot != std::string_view::npos) {
        output.sourceFormat = std::string(inputPath.substr(lastDot + 1));
    }
    output.sourcePath = std::string(inputPath);
    
    // IMPORTANT: Process skeletons BEFORE meshes
    // Mesh processing needs the skeleton's joint name-to-index mapping
    // to correctly remap vertex joint indices from Assimp order to OZZ order
    reportProgress(0.2f, "Processing skeletons");
    if (!processSkeletons(scene, output)) {
        return false;
    }
    
    reportProgress(0.4f, "Processing meshes");
    if (!processMeshes(scene, output)) {
        return false;
    }
    
    reportProgress(0.6f, "Processing materials");
    if (!processMaterials(scene, output)) {
        return false;
    }
    
    reportProgress(0.8f, "Processing animations");
    if (!processAnimations(scene, output)) {
        return false;
    }
    
    reportProgress(0.9f, "Extracting embedded textures");
    if (!processEmbeddedTextures(scene, output)) {
        return false;
    }

    reportProgress(0.95f, "Processing scene nodes");
    if (!processNodes(scene, output)) {
        return false;
    }

    reportProgress(1.0f, "Complete");
    
    return true;
}

bool AssetImporter::processMeshes(const aiScene* scene, ImportedScene& output) {
    output.meshes.resize(scene->mNumMeshes);
    
    for (unsigned int meshIdx = 0; meshIdx < scene->mNumMeshes; ++meshIdx) {
        const aiMesh* mesh = scene->mMeshes[meshIdx];
        ImportedMesh& outMesh = output.meshes[meshIdx];
        
        outMesh.name = mesh->mName.C_Str();
        outMesh.vertexCount = mesh->mNumVertices;
        outMesh.indexCount = mesh->mNumFaces * 3;
        outMesh.use32bitIndices = outMesh.vertexCount > 65535;
        
        VertexLayout::Builder layoutBuilder;
        layoutBuilder.add(VertexSem::Position, VertexType::Float3);
        
        if (mesh->HasNormals()) {
            layoutBuilder.add(VertexSem::Normal, VertexType::Float3);
        }
        if (mesh->HasTextureCoords(0)) {
            layoutBuilder.add(VertexSem::UV0, VertexType::Float2);
        }
        if (mesh->HasTangentsAndBitangents()) {
            layoutBuilder.add(VertexSem::Tangent, VertexType::Float4);
        }
        layoutBuilder.add(VertexSem::Color0, VertexType::Float4);
        if (mesh->HasBones()) {
            layoutBuilder.add(VertexSem::Joints0, VertexType::UByte4);
            layoutBuilder.add(VertexSem::Weights0, VertexType::Float4);
        }
        
        outMesh.layout = layoutBuilder.build();
        size_t stride = outMesh.layout.stride();
        outMesh.vertexData.resize(outMesh.vertexCount * stride);
        
        for (unsigned int v = 0; v < mesh->mNumVertices; ++v) {
            uint8_t* dst = outMesh.vertexData.data() + v * stride;
            
            const VertexAttr* posAttr = outMesh.layout.find(VertexSem::Position);
            if (posAttr) {
                float* pos = reinterpret_cast<float*>(dst + posAttr->offset);
                pos[0] = mesh->mVertices[v].x * m_scaleFactor;
                pos[1] = mesh->mVertices[v].y * m_scaleFactor;
                pos[2] = mesh->mVertices[v].z * m_scaleFactor;
            }
            
            const VertexAttr* normAttr = outMesh.layout.find(VertexSem::Normal);
            if (normAttr && mesh->HasNormals()) {
                float* norm = reinterpret_cast<float*>(dst + normAttr->offset);
                norm[0] = mesh->mNormals[v].x;
                norm[1] = mesh->mNormals[v].y;
                norm[2] = mesh->mNormals[v].z;
            }
            
            const VertexAttr* uvAttr = outMesh.layout.find(VertexSem::UV0);
            if (uvAttr && mesh->HasTextureCoords(0)) {
                float* uv = reinterpret_cast<float*>(dst + uvAttr->offset);
                uv[0] = mesh->mTextureCoords[0][v].x;
                uv[1] = m_flipUVs ? (1.0f - mesh->mTextureCoords[0][v].y) : mesh->mTextureCoords[0][v].y;
            }
            
            const VertexAttr* tanAttr = outMesh.layout.find(VertexSem::Tangent);
            if (tanAttr && mesh->HasTangentsAndBitangents()) {
                float* tan = reinterpret_cast<float*>(dst + tanAttr->offset);
                tan[0] = mesh->mTangents[v].x;
                tan[1] = mesh->mTangents[v].y;
                tan[2] = mesh->mTangents[v].z;
                tan[3] = 1.0f;
            }
            
            const VertexAttr* colAttr = outMesh.layout.find(VertexSem::Color0);
            if (colAttr) {
                float* col = reinterpret_cast<float*>(dst + colAttr->offset);
                if (mesh->HasVertexColors(0)) {
                    col[0] = mesh->mColors[0][v].r;
                    col[1] = mesh->mColors[0][v].g;
                    col[2] = mesh->mColors[0][v].b;
                    col[3] = mesh->mColors[0][v].a;
                } else {
                    col[0] = 1.0f;
                    col[1] = 1.0f;
                    col[2] = 1.0f;
                    col[3] = 1.0f;
                }
            }
        }
        
        size_t indexSize = outMesh.use32bitIndices ? 4 : 2;
        outMesh.indexData.resize(outMesh.indexCount * indexSize);
        
        if (outMesh.use32bitIndices) {
            uint32_t* indices = reinterpret_cast<uint32_t*>(outMesh.indexData.data());
            for (unsigned int f = 0; f < mesh->mNumFaces; ++f) {
                for (unsigned int i = 0; i < 3; ++i) {
                    indices[f * 3 + i] = mesh->mFaces[f].mIndices[i];
                }
            }
        } else {
            uint16_t* indices = reinterpret_cast<uint16_t*>(outMesh.indexData.data());
            for (unsigned int f = 0; f < mesh->mNumFaces; ++f) {
                for (unsigned int i = 0; i < 3; ++i) {
                    indices[f * 3 + i] = static_cast<uint16_t>(mesh->mFaces[f].mIndices[i]);
                }
            }
        }
        
        outMesh.boundsMin = Vec3(1e30f, 1e30f, 1e30f);
        outMesh.boundsMax = Vec3(-1e30f, -1e30f, -1e30f);
        for (unsigned int v = 0; v < mesh->mNumVertices; ++v) {
            float x = mesh->mVertices[v].x * m_scaleFactor;
            float y = mesh->mVertices[v].y * m_scaleFactor;
            float z = mesh->mVertices[v].z * m_scaleFactor;
            
            outMesh.boundsMin.x = std::min(outMesh.boundsMin.x, x);
            outMesh.boundsMin.y = std::min(outMesh.boundsMin.y, y);
            outMesh.boundsMin.z = std::min(outMesh.boundsMin.z, z);
            outMesh.boundsMax.x = std::max(outMesh.boundsMax.x, x);
            outMesh.boundsMax.y = std::max(outMesh.boundsMax.y, y);
            outMesh.boundsMax.z = std::max(outMesh.boundsMax.z, z);
        }
        
        if (mesh->mMaterialIndex >= 0) {
            ImportedMesh::SubMesh sub;
            sub.indexStart = 0;
            sub.indexCount = outMesh.indexCount;
            sub.materialIndex = mesh->mMaterialIndex;
            outMesh.submeshes.push_back(sub);
        }
        
        if (mesh->HasBones()) {
            outMesh.skeletonIndex = 0;
            outMesh.boneRemap.resize(mesh->mNumVertices, 0);
            
            // Build mapping from bone name to OZZ skeleton index
            // IMPORTANT: Assimp's bone order (mesh->mBones) differs from OZZ's
            // skeleton order (node tree traversal), so we must remap indices
            std::map<std::string, int> boneNameToOzzIndex;
            if (!output.skeletons.empty()) {
                for (size_t i = 0; i < output.skeletons[0].bones.size(); ++i) {
                    boneNameToOzzIndex[output.skeletons[0].bones[i].name] = static_cast<int>(i);
                }
            }
            
            // Remap Assimp bone indices to OZZ skeleton indices
            // Also remap inverse bind matrices to match OZZ order
            std::vector<int> assimpToOzz(mesh->mNumBones, 0);
            std::map<int, Mat4> ozzIndexToOffset;
            int maxOzzIndex = 0;
            
            for (unsigned int b = 0; b < mesh->mNumBones; ++b) {
                const aiBone* bone = mesh->mBones[b];
                std::string boneName = bone->mName.C_Str();
                
                auto it = boneNameToOzzIndex.find(boneName);
                if (it != boneNameToOzzIndex.end()) {
                    assimpToOzz[b] = it->second;
                    
                    // Transpose from Assimp's row-major to GLM's column-major
                    const aiMatrix4x4& am = bone->mOffsetMatrix;
                    Mat4 offset;
                    for (int row = 0; row < 4; ++row) {
                        for (int col = 0; col < 4; ++col) {
                            offset[col][row] = am[row][col];
                        }
                    }
                    ozzIndexToOffset[it->second] = offset;
                    maxOzzIndex = std::max(maxOzzIndex, it->second);
                }
            }
            
            // Store inverse bind matrices in OZZ skeleton order
            outMesh.boneOffsets.resize(maxOzzIndex + 1, Mat4(1.0f));
            for (const auto& [ozzIdx, offset] : ozzIndexToOffset) {
                outMesh.boneOffsets[ozzIdx] = offset;
            }
            
            // Build vertex joint indices and weights
            // Store up to 4 influences per vertex
            std::vector<std::array<uint8_t, 4>> jointIndices(mesh->mNumVertices);
            std::vector<Vec4> jointWeights(mesh->mNumVertices, Vec4(0,0,0,0));
            
            for (auto& ji : jointIndices) {
                ji = {0, 0, 0, 0};
            }
            
            for (unsigned int b = 0; b < mesh->mNumBones; ++b) {
                const aiBone* bone = mesh->mBones[b];
                int ozzIdx = assimpToOzz[b];  // Use remapped index!
                
                for (unsigned int w = 0; w < bone->mNumWeights; ++w) {
                    unsigned int vid = bone->mWeights[w].mVertexId;
                    float weight = bone->mWeights[w].mWeight;
                    
                    // Find empty slot for this vertex
                    for (int j = 0; j < 4; ++j) {
                        if (jointWeights[vid][j] == 0.0f) {
                            jointIndices[vid][static_cast<size_t>(j)] = static_cast<uint8_t>(ozzIdx);
                            jointWeights[vid][j] = weight;
                            break;
                        }
                    }
                }
            }
            
            // IMPORTANT: Normalize weights so they sum to 1.0
            // Assimp does NOT guarantee normalized weights
            // Without normalization, vertices may scale incorrectly
            for (unsigned int v = 0; v < mesh->mNumVertices; ++v) {
                float sum = jointWeights[v].x + jointWeights[v].y + jointWeights[v].z + jointWeights[v].w;
                if (sum > 0.0001f) {
                    jointWeights[v].x /= sum;
                    jointWeights[v].y /= sum;
                    jointWeights[v].z /= sum;
                    jointWeights[v].w /= sum;
                } else {
                    // No weights: bind to root joint
                    jointWeights[v] = Vec4(1.0f, 0.0f, 0.0f, 0.0f);
                    jointIndices[v] = {0, 0, 0, 0};
                }
            }
            
            const VertexAttr* jointAttr = outMesh.layout.find(VertexSem::Joints0);
            const VertexAttr* weightAttr = outMesh.layout.find(VertexSem::Weights0);
            
            for (unsigned int v = 0; v < mesh->mNumVertices; ++v) {
                uint8_t* dst = outMesh.vertexData.data() + v * stride;
                
                if (jointAttr) {
                    std::memcpy(dst + jointAttr->offset, jointIndices[v].data(), 4);
                }
                if (weightAttr) {
                    std::memcpy(dst + weightAttr->offset, &jointWeights[v], sizeof(Vec4));
                }
            }
        }
    }
    
    return true;
}

bool AssetImporter::processNodes(const aiScene* scene, ImportedScene& output) {
    if (!scene->mRootNode) {
        return true;
    }

    auto decomposeTRS = [](const aiMatrix4x4& m, Vec3& t, Quat& r, Vec3& s) {
        aiVector3D pos, scale;
        aiQuaternion rot;
        m.Decompose(scale, rot, pos);
        t = Vec3(pos.x, pos.y, pos.z);
        r = Quat(rot.w, rot.x, rot.y, rot.z);
        s = Vec3(scale.x, scale.y, scale.z);
    };

    std::function<int(const aiNode*)> buildNode;
    buildNode = [&](const aiNode* node) -> int {
        int idx = static_cast<int>(output.nodes.size());
        SceneNode sn;
        sn.name = node->mName.C_Str();
        decomposeTRS(node->mTransformation, sn.translation, sn.rotation, sn.scale);

        if (node->mNumMeshes > 0) {
            sn.meshIndex = static_cast<int>(node->mMeshes[0]);
            if (sn.meshIndex >= 0 && sn.meshIndex < static_cast<int>(output.meshes.size())) {
                const auto& mesh = output.meshes[sn.meshIndex];
                sn.materialIndex = mesh.submeshes.empty() ? -1
                    : static_cast<int>(mesh.submeshes[0].materialIndex);
            }
        }

        output.nodes.push_back(sn);

        for (unsigned int i = 0; i < node->mNumChildren; ++i) {
            int childIdx = buildNode(node->mChildren[i]);
            output.nodes[idx].children.push_back(childIdx);
        }
        return idx;
    };

    buildNode(scene->mRootNode);
    return true;
}
bool AssetImporter::processMaterials(const aiScene* scene, ImportedScene& output) {
    output.materials.resize(scene->mNumMaterials);
    
    for (unsigned int matIdx = 0; matIdx < scene->mNumMaterials; ++matIdx) {
        const aiMaterial* mat = scene->mMaterials[matIdx];
        ImportedMaterial& outMat = output.materials[matIdx];
        
        aiString name;
        if (mat->Get(AI_MATKEY_NAME, name) == AI_SUCCESS) {
            outMat.name = name.C_Str();
        }
        
        aiColor4D color;
        if (mat->Get(AI_MATKEY_COLOR_DIFFUSE, color) == AI_SUCCESS) {
            outMat.baseColor = Vec4(color.r, color.g, color.b, color.a);
        }
        
        aiColor4D emissive;
        if (mat->Get(AI_MATKEY_COLOR_EMISSIVE, emissive) == AI_SUCCESS) {
            outMat.emissive = Vec3(emissive.r, emissive.g, emissive.b);
        }
        
        float metallic;
        if (mat->Get(AI_MATKEY_METALLIC_FACTOR, metallic) == AI_SUCCESS) {
            outMat.metallic = metallic;
        }
        
        float roughness;
        if (mat->Get(AI_MATKEY_ROUGHNESS_FACTOR, roughness) == AI_SUCCESS) {
            outMat.roughness = roughness;
        }
        
        float opacity;
        if (mat->Get(AI_MATKEY_OPACITY, opacity) == AI_SUCCESS) {
            if (opacity < 1.0f) {
                outMat.flags |= ImportedMaterial::AlphaBlend;
                outMat.alphaMode = ImportedMaterial::AlphaMode::Blend;
            }
        }

        aiString alphaModeStr;
        if (mat->Get(AI_MATKEY_GLTF_ALPHAMODE, alphaModeStr) == AI_SUCCESS) {
            std::string mode(alphaModeStr.C_Str());
            // Normalize to uppercase for case-insensitive comparison
            for (auto& c : mode) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));

            if (mode == "OPAQUE") {
                outMat.alphaMode = ImportedMaterial::AlphaMode::Opaque;
            } else if (mode == "MASK") {
                outMat.alphaMode = ImportedMaterial::AlphaMode::Mask;
                outMat.flags |= ImportedMaterial::AlphaTest;
            } else if (mode == "BLEND") {
                outMat.alphaMode = ImportedMaterial::AlphaMode::Blend;
                outMat.flags |= ImportedMaterial::AlphaBlend;
            }
        }
        std::cout << "  [DEBUG] Material \"" << outMat.name
                  << "\" gltf.alphaMode=\"" << alphaModeStr.C_Str()
                  << "\" -> " << static_cast<int>(outMat.alphaMode) << std::endl;

        float alphaCutoff;
        if (mat->Get(AI_MATKEY_GLTF_ALPHACUTOFF, alphaCutoff) == AI_SUCCESS) {
            outMat.alphaCutoff = alphaCutoff;
        }

        int doubleSided = 0;
        if (mat->Get(AI_MATKEY_TWOSIDED, doubleSided) == AI_SUCCESS && doubleSided) {
            outMat.flags |= ImportedMaterial::DoubleSided;
        }

        aiString texPath;
        if (mat->GetTexture(aiTextureType_DIFFUSE, 0, &texPath) == AI_SUCCESS) {
            outMat.albedoTexture = texPath.C_Str();
        }
        if (mat->GetTexture(aiTextureType_NORMALS, 0, &texPath) == AI_SUCCESS) {
            outMat.normalTexture = texPath.C_Str();
        }
        if (mat->GetTexture(aiTextureType_METALNESS, 0, &texPath) == AI_SUCCESS) {
            outMat.metallicRoughnessTexture = texPath.C_Str();
        }
        if (mat->GetTexture(aiTextureType_EMISSIVE, 0, &texPath) == AI_SUCCESS) {
            outMat.emissiveTexture = texPath.C_Str();
        }
    }
    
    return true;
}

bool AssetImporter::processSkeletons(const aiScene* scene, ImportedScene& output) {
    if (!scene->mRootNode) {
        return true;
    }
    
    ImportedSkeleton skeleton;
    skeleton.name = "skeleton";
    
    // Collect all bones that have vertex weights (skinning bones)
    // These have valid offset matrices (inverse bind matrices)
    std::map<std::string, std::pair<aiMatrix4x4, int>> boneData;
    for (unsigned int m = 0; m < scene->mNumMeshes; ++m) {
        const aiMesh* mesh = scene->mMeshes[m];
        for (unsigned int b = 0; b < mesh->mNumBones; ++b) {
            std::string name = mesh->mBones[b]->mName.C_Str();
            boneData[name] = {mesh->mBones[b]->mOffsetMatrix, -1};
        }
    }
    
    if (boneData.empty()) {
        return true;
    }
    
    // Mark all nodes that are part of the skeleton tree
    // A node is needed if:
    // 1. It has vertex weights (is a skinning bone), OR
    // 2. It is an ancestor of a skinning bone (intermediate joint)
    // IMPORTANT: We must NOT skip intermediate joints, or the skeleton
    // hierarchy will collapse and skinning will be wrong
    std::map<const aiNode*, bool> isSkeletonNode;
    std::function<bool(const aiNode*)> markSkeletonNodes = [&](const aiNode* n) {
        bool needed = (boneData.find(n->mName.C_Str()) != boneData.end());
        for (unsigned int i = 0; i < n->mNumChildren; ++i) {
            if (markSkeletonNodes(n->mChildren[i])) {
                needed = true;
            }
        }
        isSkeletonNode[n] = needed;
        return needed;
    };
    markSkeletonNodes(scene->mRootNode);
    
    // Build skeleton hierarchy preserving full tree structure
    // Each node gets its local transform from aiNode::mTransformation
    std::function<void(const aiNode*, int)> processNode;
    processNode = [&](const aiNode* node, int parentIdx) {
        if (!isSkeletonNode[node]) return;
        
        std::string nodeName = node->mName.C_Str();
        auto it = boneData.find(nodeName);
        bool hasWeights = (it != boneData.end());
        
        ImportedBone bone;
        bone.name = nodeName;
        bone.parentIndex = parentIdx;
        
        if (hasWeights) {
            // Offset matrix (inverse bind matrix) from Assimp
            // Transpose from Assimp's row-major to GLM's column-major
            const aiMatrix4x4& am = it->second.first;
            for (int row = 0; row < 4; ++row) {
                for (int col = 0; col < 4; ++col) {
                    bone.offsetMatrix[col][row] = am[row][col];
                }
            }
        } else {
            // Intermediate joint: no vertex weights, use identity offset
            bone.offsetMatrix = Mat4(1.0f);
        }
        
        aiVector3D t, s;
        aiQuaternion r;
        node->mTransformation.Decompose(s, r, t);
        bone.localPosition = Vec3(t.x, t.y, t.z);
        bone.localRotation = Quat(r.w, r.x, r.y, r.z);
        bone.localScale = Vec3(s.x, s.y, s.z);
        
        int currentIdx = static_cast<int>(skeleton.bones.size());
        skeleton.bones.push_back(bone);
        
        if (hasWeights) {
            it->second.second = currentIdx;
        }
        
        for (unsigned int i = 0; i < node->mNumChildren; ++i) {
            processNode(node->mChildren[i], currentIdx);
        }
    };
    
    processNode(scene->mRootNode, -1);
    
    if (!skeleton.bones.empty()) {
        output.skeletons.push_back(std::move(skeleton));
    }
    
    return true;
}

bool AssetImporter::processAnimations(const aiScene* scene, ImportedScene& output) {
    output.animations.resize(scene->mNumAnimations);
    
    for (unsigned int animIdx = 0; animIdx < scene->mNumAnimations; ++animIdx) {
        const aiAnimation* anim = scene->mAnimations[animIdx];
        ImportedAnimation& outAnim = output.animations[animIdx];
        
        outAnim.name = anim->mName.C_Str();
        if (outAnim.name.empty()) {
            outAnim.name = "animation_" + std::to_string(animIdx);
        }
        
        float ticksPerSecond = anim->mTicksPerSecond > 0 ? static_cast<float>(anim->mTicksPerSecond) : 24.0f;
        outAnim.ticksPerSecond = ticksPerSecond;
        outAnim.duration = static_cast<float>(anim->mDuration / ticksPerSecond);
        
        for (unsigned int c = 0; c < anim->mNumChannels; ++c) {
            const aiNodeAnim* channel = anim->mChannels[c];
            
            ImportedAnimationChannel outChannel;
            outChannel.boneName = channel->mNodeName.C_Str();
            
            if (channel->mNumPositionKeys > 0) {
                outChannel.path = ImportedAnimationChannel::Translation;
                outChannel.times.resize(channel->mNumPositionKeys);
                outChannel.positions.resize(channel->mNumPositionKeys);
                for (unsigned int k = 0; k < channel->mNumPositionKeys; ++k) {
                    outChannel.times[k] = static_cast<float>(channel->mPositionKeys[k].mTime / ticksPerSecond);
                    outChannel.positions[k] = Vec3(
                        channel->mPositionKeys[k].mValue.x,
                        channel->mPositionKeys[k].mValue.y,
                        channel->mPositionKeys[k].mValue.z
                    );
                }
                outAnim.channels.push_back(outChannel);
            }
            
            if (channel->mNumRotationKeys > 0) {
                ImportedAnimationChannel rotChannel;
                rotChannel.boneName = channel->mNodeName.C_Str();
                rotChannel.path = ImportedAnimationChannel::Rotation;
                rotChannel.times.resize(channel->mNumRotationKeys);
                rotChannel.rotations.resize(channel->mNumRotationKeys);
                for (unsigned int k = 0; k < channel->mNumRotationKeys; ++k) {
                    rotChannel.times[k] = static_cast<float>(channel->mRotationKeys[k].mTime / ticksPerSecond);
                    // IMPORTANT: Quaternion format conversion!
                    // Assimp stores (x, y, z, w)
                    // GLM expects (w, x, y, z) in constructor
                    // Wrong order will cause completely broken animation
                    rotChannel.rotations[k] = Quat(
                        channel->mRotationKeys[k].mValue.w,
                        channel->mRotationKeys[k].mValue.x,
                        channel->mRotationKeys[k].mValue.y,
                        channel->mRotationKeys[k].mValue.z
                    );
                }
                outAnim.channels.push_back(rotChannel);
            }
            
            if (channel->mNumScalingKeys > 0) {
                ImportedAnimationChannel scaleChannel;
                scaleChannel.boneName = channel->mNodeName.C_Str();
                scaleChannel.path = ImportedAnimationChannel::Scale;
                scaleChannel.times.resize(channel->mNumScalingKeys);
                scaleChannel.scales.resize(channel->mNumScalingKeys);
                for (unsigned int k = 0; k < channel->mNumScalingKeys; ++k) {
                    scaleChannel.times[k] = static_cast<float>(channel->mScalingKeys[k].mTime / ticksPerSecond);
                    scaleChannel.scales[k] = Vec3(
                        channel->mScalingKeys[k].mValue.x,
                        channel->mScalingKeys[k].mValue.y,
                        channel->mScalingKeys[k].mValue.z
                    );
                }
                outAnim.channels.push_back(scaleChannel);
            }
        }
    }
    
    return true;
}

bool AssetImporter::processEmbeddedTextures(const aiScene* scene, ImportedScene& output) {
    if (!scene->mTextures) return true;
    
    output.embeddedTextures.resize(scene->mNumTextures);
    
    for (unsigned int i = 0; i < scene->mNumTextures; ++i) {
        const aiTexture* tex = scene->mTextures[i];
        EmbeddedTexture& outTex = output.embeddedTextures[i];
        
        outTex.name = tex->mFilename.C_Str();
        if (outTex.name.empty()) {
            outTex.name = "embedded_" + std::to_string(i);
        }
        
        if (tex->mHeight == 0) {
            outTex.isCompressed = true;
            outTex.data.resize(tex->mWidth);
            std::memcpy(outTex.data.data(), tex->pcData, tex->mWidth);
        } else {
            outTex.width = tex->mWidth;
            outTex.height = tex->mHeight;
            outTex.data.resize(tex->mWidth * tex->mHeight * 4);
            std::memcpy(outTex.data.data(), tex->pcData, outTex.data.size());
        }
    }
    
    for (auto& mat : output.materials) {
        auto resolveTexture = [&](std::string& texPath) {
            if (texPath.empty()) return;
            if (texPath[0] == '*') {
                int idx = std::stoi(texPath.substr(1));
                if (idx >= 0 && idx < static_cast<int>(output.embeddedTextures.size())) {
                    texPath = output.embeddedTextures[idx].name;
                }
            }
        };
        resolveTexture(mat.albedoTexture);
        resolveTexture(mat.normalTexture);
        resolveTexture(mat.metallicRoughnessTexture);
        resolveTexture(mat.emissiveTexture);
    }
    
    return true;
}

}
}
