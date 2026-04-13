#include "OzzConverter.h"
#include "AssetImporter.h"

#include <ozz/animation/offline/raw_skeleton.h>
#include <ozz/animation/offline/skeleton_builder.h>
#include <ozz/animation/offline/raw_animation.h>
#include <ozz/animation/offline/animation_builder.h>
#include <ozz/animation/runtime/skeleton.h>
#include <ozz/animation/runtime/animation.h>
#include <ozz/base/io/archive.h>
#include <ozz/base/io/stream.h>

#include <assimp/scene.h>

#include <fstream>
#include <set>
#include <queue>
#include <functional>

namespace spt3d {
namespace tools {

OzzConverter::OzzConverter() = default;
OzzConverter::~OzzConverter() = default;

bool OzzConverter::convertSkeleton(const ImportedSkeleton& input,
                                   const std::string& outputPath) {
    using namespace ozz::animation::offline;
    
    if (input.bones.empty()) {
        m_lastError = "Empty skeleton";
        return false;
    }
    
    RawSkeleton rawSkeleton;
    
    auto findChildren = [&](int parentIdx) -> std::vector<int> {
        std::vector<int> children;
        for (size_t i = 0; i < input.bones.size(); ++i) {
            if (input.bones[i].parentIndex == parentIdx) {
                children.push_back(static_cast<int>(i));
            }
        }
        return children;
    };
    
    std::function<void(int, RawSkeleton::Joint*)> buildJoint;
    buildJoint = [&](int boneIdx, RawSkeleton::Joint* joint) {
        if (boneIdx < 0 || boneIdx >= static_cast<int>(input.bones.size())) return;
        
        const ImportedBone& bone = input.bones[boneIdx];
        joint->name = bone.name;
        
        joint->transform.translation = ozz::math::Float3(
            bone.localPosition.x, bone.localPosition.y, bone.localPosition.z);
        joint->transform.rotation = ozz::math::Quaternion(
            bone.localRotation.x, bone.localRotation.y, bone.localRotation.z, bone.localRotation.w);
        joint->transform.scale = ozz::math::Float3(
            bone.localScale.x, bone.localScale.y, bone.localScale.z);
        
        auto children = findChildren(boneIdx);
        joint->children.resize(children.size());
        
        for (size_t i = 0; i < children.size(); ++i) {
            buildJoint(children[i], &joint->children[i]);
        }
    };
    
    int rootIdx = -1;
    for (size_t i = 0; i < input.bones.size(); ++i) {
        if (input.bones[i].parentIndex == -1) {
            rootIdx = static_cast<int>(i);
            break;
        }
    }
    
    if (rootIdx < 0) {
        m_lastError = "No root bone found";
        return false;
    }
    
    rawSkeleton.roots.resize(1);
    buildJoint(rootIdx, &rawSkeleton.roots[0]);
    
    SkeletonBuilder builder;
    ozz::unique_ptr<ozz::animation::Skeleton> skeleton = builder(rawSkeleton);
    
    if (!skeleton) {
        m_lastError = "Failed to build OZZ skeleton";
        return false;
    }
    
    ozz::io::File file(outputPath.c_str(), "wb");
    if (!file.opened()) {
        m_lastError = "Failed to open file for writing: " + outputPath;
        return false;
    }
    
    ozz::io::OArchive archive(&file);
    archive << *skeleton;
    
    return true;
}

bool OzzConverter::convertAnimation(const ImportedAnimation& input,
                                    const ImportedSkeleton& skeleton,
                                    const std::string& outputPath) {
    using namespace ozz::animation::offline;
    
    if (input.duration <= 0.f) {
        m_lastError = "Invalid animation duration";
        return false;
    }
    
    RawAnimation rawAnim;
    rawAnim.name = input.name;
    rawAnim.duration = input.duration;
    
    size_t jointCount = skeleton.bones.size();
    rawAnim.tracks.resize(jointCount);
    
    for (size_t j = 0; j < jointCount; ++j) {
        RawAnimation::JointTrack& track = rawAnim.tracks[j];
        const std::string& boneName = skeleton.bones[j].name;
        
        for (const auto& channel : input.channels) {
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
        
        if (track.translations.empty()) {
            track.translations.resize(1);
            track.translations[0].time = 0.f;
            track.translations[0].value = ozz::math::Float3(0.f, 0.f, 0.f);
        }
        if (track.rotations.empty()) {
            track.rotations.resize(1);
            track.rotations[0].time = 0.f;
            track.rotations[0].value = ozz::math::Quaternion::identity();
        }
        if (track.scales.empty()) {
            track.scales.resize(1);
            track.scales[0].time = 0.f;
            track.scales[0].value = ozz::math::Float3(1.f, 1.f, 1.f);
        }
    }
    
    AnimationBuilder builder;
    ozz::unique_ptr<ozz::animation::Animation> animation = builder(rawAnim);
    
    if (!animation) {
        m_lastError = "Failed to build OZZ animation";
        return false;
    }
    
    ozz::io::File file(outputPath.c_str(), "wb");
    if (!file.opened()) {
        m_lastError = "Failed to open file for writing: " + outputPath;
        return false;
    }
    
    ozz::io::OArchive archive(&file);
    archive << *animation;
    
    return true;
}

bool OzzConverter::convertSkeletonFromAssimp(const aiScene* scene,
                                             const std::string& outputPath) {
    if (!scene || !scene->mRootNode) {
        m_lastError = "Invalid scene";
        return false;
    }
    
    std::set<std::string> boneNames;
    for (unsigned int m = 0; m < scene->mNumMeshes; ++m) {
        const aiMesh* mesh = scene->mMeshes[m];
        for (unsigned int b = 0; b < mesh->mNumBones; ++b) {
            boneNames.insert(mesh->mBones[b]->mName.C_Str());
        }
    }
    
    if (boneNames.empty()) {
        m_lastError = "No bones found in scene";
        return false;
    }
    
    using namespace ozz::animation::offline;
    
    std::function<RawSkeleton::Joint(const aiNode*, bool)> buildJoint;
    buildJoint = [&](const aiNode* node, bool isBone) -> RawSkeleton::Joint {
        RawSkeleton::Joint joint;
        joint.name = node->mName.C_Str();
        
        aiVector3D pos, scale;
        aiQuaternion rot;
        node->mTransformation.Decompose(scale, rot, pos);
        
        joint.transform.translation = ozz::math::Float3(pos.x, pos.y, pos.z);
        joint.transform.rotation = ozz::math::Quaternion(rot.x, rot.y, rot.z, rot.w);
        joint.transform.scale = ozz::math::Float3(scale.x, scale.y, scale.z);
        
        for (unsigned int i = 0; i < node->mNumChildren; ++i) {
            const aiNode* child = node->mChildren[i];
            bool childIsBone = boneNames.count(child->mName.C_Str()) > 0;
            
            if (childIsBone || isBone) {
                joint.children.push_back(buildJoint(child, childIsBone));
            }
        }
        
        return joint;
    };
    
    RawSkeleton rawSkeleton;
    bool rootIsBone = boneNames.count(scene->mRootNode->mName.C_Str()) > 0;
    rawSkeleton.roots.push_back(buildJoint(scene->mRootNode, rootIsBone));
    
    SkeletonBuilder builder;
    ozz::unique_ptr<ozz::animation::Skeleton> skeleton = builder(rawSkeleton);
    
    if (!skeleton) {
        m_lastError = "Failed to build OZZ skeleton from Assimp scene";
        return false;
    }
    
    ozz::io::File file(outputPath.c_str(), "wb");
    if (!file.opened()) {
        m_lastError = "Failed to open file for writing: " + outputPath;
        return false;
    }
    
    ozz::io::OArchive archive(&file);
    archive << *skeleton;
    
    return true;
}

bool OzzConverter::convertAnimationFromAssimp(const aiScene* scene,
                                              const aiScene* skeletonScene,
                                              const std::string& skeletonPath,
                                              const std::string& outputDir,
                                              const std::string& baseName) {
    if (!scene || scene->mNumAnimations == 0) {
        m_lastError = "No animations in scene";
        return false;
    }
    
    ozz::io::File skelFile(skeletonPath.c_str(), "rb");
    if (!skelFile.opened()) {
        m_lastError = "Failed to open skeleton file: " + skeletonPath;
        return false;
    }
    
    ozz::animation::Skeleton skeleton;
    ozz::io::IArchive archive(&skelFile);
    archive >> skeleton;
    
    const size_t jointCount = skeleton.num_joints();
    auto jointNames = skeleton.joint_names();
    
    for (unsigned int a = 0; a < scene->mNumAnimations; ++a) {
        const aiAnimation* anim = scene->mAnimations[a];
        
        using namespace ozz::animation::offline;
        
        RawAnimation rawAnim;
        rawAnim.name = anim->mName.C_Str();
        rawAnim.duration = anim->mDuration / (anim->mTicksPerSecond > 0 ? anim->mTicksPerSecond : 24.0);
        rawAnim.tracks.resize(jointCount);
        
        for (size_t j = 0; j < jointCount; ++j) {
            RawAnimation::JointTrack& track = rawAnim.tracks[j];
            std::string jointName = jointNames[j];
            
            const aiNodeAnim* nodeAnim = nullptr;
            for (unsigned int ch = 0; ch < anim->mNumChannels; ++ch) {
                if (anim->mChannels[ch]->mNodeName.C_Str() == jointName) {
                    nodeAnim = anim->mChannels[ch];
                    break;
                }
            }
            
            if (nodeAnim) {
                if (nodeAnim->mNumPositionKeys > 0) {
                    track.translations.resize(nodeAnim->mNumPositionKeys);
                    for (unsigned int k = 0; k < nodeAnim->mNumPositionKeys; ++k) {
                        const auto& key = nodeAnim->mPositionKeys[k];
                        track.translations[k].time = static_cast<float>(key.mTime / anim->mDuration);
                        track.translations[k].value = ozz::math::Float3(
                            key.mValue.x, key.mValue.y, key.mValue.z);
                    }
                }
                
                if (nodeAnim->mNumRotationKeys > 0) {
                    track.rotations.resize(nodeAnim->mNumRotationKeys);
                    for (unsigned int k = 0; k < nodeAnim->mNumRotationKeys; ++k) {
                        const auto& key = nodeAnim->mRotationKeys[k];
                        track.rotations[k].time = static_cast<float>(key.mTime / anim->mDuration);
                        track.rotations[k].value = ozz::math::Quaternion(
                            key.mValue.x, key.mValue.y, key.mValue.z, key.mValue.w);
                    }
                }
                
                if (nodeAnim->mNumScalingKeys > 0) {
                    track.scales.resize(nodeAnim->mNumScalingKeys);
                    for (unsigned int k = 0; k < nodeAnim->mNumScalingKeys; ++k) {
                        const auto& key = nodeAnim->mScalingKeys[k];
                        track.scales[k].time = static_cast<float>(key.mTime / anim->mDuration);
                        track.scales[k].value = ozz::math::Float3(
                            key.mValue.x, key.mValue.y, key.mValue.z);
                    }
                }
            }
            
            if (track.translations.empty()) {
                track.translations.resize(1);
                track.translations[0].time = 0.f;
                track.translations[0].value = ozz::math::Float3(0.f, 0.f, 0.f);
            }
            if (track.rotations.empty()) {
                track.rotations.resize(1);
                track.rotations[0].time = 0.f;
                track.rotations[0].value = ozz::math::Quaternion::identity();
            }
            if (track.scales.empty()) {
                track.scales.resize(1);
                track.scales[0].time = 0.f;
                track.scales[0].value = ozz::math::Float3(1.f, 1.f, 1.f);
            }
        }
        
        AnimationBuilder builder;
        ozz::unique_ptr<ozz::animation::Animation> animation = builder(rawAnim);
        
        if (!animation) {
            continue;
        }
        
        std::string animPath = outputDir + "/" + baseName + "_anim" + std::to_string(a) + ".ozz.bin";
        ozz::io::File outFile(animPath.c_str(), "wb");
        if (outFile.opened()) {
            ozz::io::OArchive outArchive(&outFile);
            outArchive << *animation;
        }
    }
    
    return true;
}

}
}
