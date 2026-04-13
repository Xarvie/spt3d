// demo.cpp — Dragon rendering demo using the Spt3D render module
//
// Driven by manifest.json (exported by OfflineTools):
//   - Auto-detects mesh count, materials, textures, alpha mode
//   - No hardcoding of model-specific details

#include "Spt3D.h"
#include "loader/ModelLoader.h"
#include "resource/LoadingBarrier.h"

#ifdef __WXGAME__
#include "vfs/VirtualFileSystem.h"
#endif

#include <cmath>
#include <ctime>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <vector>
#include <cstdlib>

#ifndef __WXGAME__
#include "vfs/providers/NativeFileSystem.h"
#endif

#include "../libs/nlohmann/json.hpp"

using json = nlohmann::json;
using namespace spt3d;

// =========================================================================
//  Configuration
// =========================================================================

static constexpr int kMaxInstances = 8;
static constexpr float kSpawnInterval = 1.0f;
static constexpr float kSpawnRadius = 3.5f;
static constexpr float kModelScale = 0.5f;

// =========================================================================
//  Manifest data
// =========================================================================

struct MeshEntry {
    std::string file;
    int materialIndex = -1;
    bool hasTangents = false;
    bool hasSkinning = false;
};

struct MaterialEntry {
    std::string name;
    std::string alphaMode = "OPAQUE";
    std::string albedoTexture;
    bool doubleSided = false;
    float baseColorFactor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float alphaCutoff = 0.5f;
};

struct ModelManifest {
    std::string model;
    std::string basePath;

    std::vector<MeshEntry> meshes;
    std::vector<MaterialEntry> materials;
    std::string skeletonFile;
    std::vector<std::string> animationFiles;
};

// =========================================================================
//  Instance data
// =========================================================================

struct Instance {
    Vec3 position;
    float rotation;
    float animOffset;
    std::unique_ptr<AnimationInstance> anim;
};

// =========================================================================
//  Application state
// =========================================================================

static struct {
  ModelManifest manifest;

  ResPtr<SkeletonData>  skelRes;
  ResPtr<AnimationData> animRes;
  std::vector<ResPtr<MeshData>> meshResList;

  std::vector<MeshHandle> gpuMeshes;
  std::vector<TexHandle> gpuTextures;
  std::vector<Material> materials;

  std::unique_ptr<ModelLoader> loader;
  LoadingBarrier barrier;

  std::vector<Instance> instances;
  float spawnTimer = 0.0f;
  int instanceCount = 0;

  std::vector<Mat4>                    transforms;
  std::vector<const AnimationInstance*> animPtrs;

  Camera3D camera;
  Camera3D lightCam;
  Camera2D uiCamera;

  TexHandle skyboxTex;
  bool skyboxLoaded = false;

  // Grass instanced rendering
  struct GrassState {
    ModelManifest            manifest;
    std::vector<ResPtr<MeshData>> meshResList;
    std::vector<MeshHandle>  gpuMeshes;
    std::vector<TexHandle>   gpuTextures;
    std::vector<Material>    materials;
    std::unique_ptr<ModelLoader> loader;
    LoadingBarrier           barrier;
    std::vector<Mat4>        transforms;
    bool loaded      = false;
    bool started     = false;
    bool manifestLoaded = false;
    std::string manifestError;
  } grass;

  MeshHandle floorMesh;
  Material   floorMaterial;
  MeshHandle cubeMesh;
  Material   cubeMaterial;
  Material   shadowCasterMat;

  // [Bloom Test] High-emissive cube for bloom testing
  MeshHandle bloomCubeMesh;
  Material   bloomCubeMaterial;

  // Orbiting box with trail particle
  MeshHandle orbitBoxMesh;
  Material   orbitBoxMaterial;
  EmitterHandle trailEmitter;

  EmitterHandle fireEmitter;
  EmitterHandle sparkleEmitter;
  bool     firePaused    = false;
  bool     trailLocal    = false;

  MeshHandle markerMesh;
  Material   markerMaterial;

  bool     loaded    = false;
  bool     manifestLoaded = false;
  bool     assetsStarted = false;
  std::string manifestError;

  float    camYaw    = 0.5f;
  float    camPitch = std::asin(0.6f);
  float    camDist  = 2.0f;
  Vec3     camTarget = Vec3(0.0f, 0.4f, 0.0f);

  float    lastTouchDist = 0.0f;
  Vec2     lastTouchMid{0.0f, 0.0f};
  bool     dragging = false;
  Vec2     dragStart{0.0f, 0.0f};
  float    dragCamYaw0 = 0.0f, dragCamPitch0 = 0.0f;

  float    shadowBias = 0.000f;
  float    shadowNormalBias = 0.00f;   // small normal offset reduces acne on curved surfaces
} g;

// =========================================================================
//  Manifest loading (async via VFS for __WXGAME__)
// =========================================================================

static MaterialEntry parseMaterialEntry(const json& m) {
    MaterialEntry mat;
    mat.name        = m.value("name", "");
    mat.alphaMode   = m.value("alphaMode", "OPAQUE");
    mat.doubleSided = m.value("doubleSided", false);
    mat.alphaCutoff = m.value("alphaCutoff", 0.5f);
    if (m.contains("baseColorFactor") && m["baseColorFactor"].is_array()
        && m["baseColorFactor"].size() >= 4) {
        for (int i = 0; i < 4; ++i)
            mat.baseColorFactor[i] = m["baseColorFactor"][i].get<float>();
    }
    if (m.contains("textures") && m["textures"].contains("albedo")) {
        auto& tex = m["textures"]["albedo"];
        if (tex.is_string()) mat.albedoTexture = tex.get<std::string>();
    }
    return mat;
}

static void loadManifest(const std::string& path) {
    g.manifestLoaded = false;
    g.manifestError.clear();
    g.manifest = ModelManifest{};

#ifdef __WXGAME__
    std::cout << "[Demo] Loading manifest via VFS: " << path << std::endl;
    auto& vfs = VirtualFileSystem::Instance();
    vfs.read(path, [path](const uint8_t* data, size_t size, bool success) {
        if (!success || !data || size == 0) {
            std::cerr << "[Demo] Failed to read manifest: " << path << std::endl;
            g.manifestError = "VFS read failed";
            g.manifestLoaded = true;
            return;
        }

        std::string jsonStr(reinterpret_cast<const char*>(data), size);
        std::cout << "[Demo] Manifest read OK, size=" << size << " bytes" << std::endl;

        try {
            json j = json::parse(jsonStr);

            g.manifest.model = j.value("model", "");
            g.manifest.basePath = path.substr(0, path.find_last_of("/\\"));

            if (j.contains("meshes") && j["meshes"].is_array()) {
                for (const auto& m : j["meshes"]) {
                    MeshEntry me;
                    me.file = m.value("file", "");
                    me.materialIndex = m.value("material", -1);
                    me.hasTangents = m.value("hasTangents", false);
                    me.hasSkinning = m.value("hasSkinning", false);
                    g.manifest.meshes.push_back(me);
                }
            }

            if (j.contains("materials") && j["materials"].is_array()) {
                for (const auto& m : j["materials"]) {
                    g.manifest.materials.push_back(parseMaterialEntry(m));
                }
            }

            if (j.contains("files")) {
                if (j["files"].contains("skeleton"))
                    g.manifest.skeletonFile = j["files"]["skeleton"].get<std::string>();
                if (j["files"].contains("animations") && j["files"]["animations"].is_array())
                    for (auto& a : j["files"]["animations"])
                        g.manifest.animationFiles.push_back(a.get<std::string>());
            }

            std::cout << "[Demo] Manifest parsed: " << g.manifest.model
                      << ", meshes=" << g.manifest.meshes.size()
                      << ", materials=" << g.manifest.materials.size()
                      << std::endl;

        } catch (const std::exception& e) {
            std::cerr << "[Demo] JSON parse error: " << e.what() << std::endl;
            g.manifestError = e.what();
        }

        g.manifestLoaded = true;
    });
#else
    std::ifstream file(path);
    if (!file.is_open()) {
        std::cerr << "[Demo] Failed to open manifest: " << path << std::endl;
        g.manifestError = "File not found";
        g.manifestLoaded = true;
        return;
    }

    try {
        json j;
        file >> j;

        g.manifest.model = j.value("model", "");
        g.manifest.basePath = path.substr(0, path.find_last_of("/\\"));

        if (j.contains("meshes") && j["meshes"].is_array()) {
            for (const auto& m : j["meshes"]) {
                MeshEntry me;
                me.file = m.value("file", "");
                me.materialIndex = m.value("material", -1);
                me.hasTangents = m.value("hasTangents", false);
                me.hasSkinning = m.value("hasSkinning", false);
                g.manifest.meshes.push_back(me);
            }
        }

        if (j.contains("materials") && j["materials"].is_array()) {
            for (const auto& m : j["materials"]) {
                g.manifest.materials.push_back(parseMaterialEntry(m));
            }
        }

        if (j.contains("files")) {
            if (j["files"].contains("skeleton"))
                g.manifest.skeletonFile = j["files"]["skeleton"].get<std::string>();
            if (j["files"].contains("animations") && j["files"]["animations"].is_array())
                for (auto& a : j["files"]["animations"])
                    g.manifest.animationFiles.push_back(a.get<std::string>());
        }

        std::cout << "[Demo] Manifest: " << g.manifest.model
                  << ", meshes=" << g.manifest.meshes.size()
                  << ", materials=" << g.manifest.materials.size()
                  << std::endl;
        g.manifestLoaded = true;
    } catch (const std::exception& e) {
        std::cerr << "[Demo] JSON parse error: " << e.what() << std::endl;
        g.manifestError = e.what();
        g.manifestLoaded = true;
    }
#endif
}

// =========================================================================
//  Resource loading callbacks
// =========================================================================

static void onResourceLoaded(ModelResult result) {
  if (!result.success) {
    std::cerr << "[Demo] Load error: " << result.error << std::endl;
    g.barrier.arrive();
    return;
  }

  if (result.mesh.ready()) {
    g.meshResList.push_back(std::move(result.mesh));
  }

  if (result.skeleton.ready()) {
    g.skelRes = std::move(result.skeleton);
    std::cout << "[Demo] Skeleton: " << g.skelRes->jointCount() << " joints" << std::endl;
  }

  if (!result.animations.empty() && result.animations[0].ready()) {
    g.animRes = std::move(result.animations[0]);
    std::cout << "[Demo] Animation: " << g.animRes->getDuration() << "s" << std::endl;
  }

  g.barrier.arrive();
}

static void onTextureLoaded(int index, const LoadResult<TextureData>& result) {
  if (result.success && result.data) {
    TexHandle tex = CreateTexture(*result.data);
    if (index >= static_cast<int>(g.gpuTextures.size()))
        g.gpuTextures.resize(index + 1);
    g.gpuTextures[index] = tex;

    std::cout << "[Demo] Texture[" << index << "] "
              << result.data->width << "x" << result.data->height << std::endl;
  }

  g.barrier.arrive();
}

// =========================================================================
//  Asset loading — driven by manifest
// =========================================================================

static void onAllAssetsReady() {
  std::cout << "[Demo] All assets ready, finalizing..." << std::endl;

  g.gpuMeshes.clear();
  g.gpuMeshes.reserve(g.meshResList.size());
  uint32_t totalVerts = 0, totalIndices = 0;

  for (size_t i = 0; i < g.meshResList.size(); ++i) {
    auto* m = g.meshResList[i].get();
    if (!m) continue;

    g.gpuMeshes.push_back(CreateMesh(*m));
    totalVerts += m->vertexCount();
    totalIndices += m->indexCount();
  }

  std::cout << "[Demo] Ready: " << g.gpuMeshes.size() << " GPU meshes, "
            << totalVerts << " verts, " << totalIndices << " indices" << std::endl;

  auto* skel = g.skelRes.get();
  if (!skel) {
    std::cerr << "[Demo] Skeleton not loaded, aborting finalization." << std::endl;
    return;
  }
  skel->inverseBindMatrices.resize(skel->jointNames.size(), Mat4(1.0f));
  for (auto& mr : g.meshResList) {
    if (mr.ready() && !mr->inverseBindPoses.empty()) {
      size_t count = std::min(skel->jointNames.size(), mr->inverseBindPoses.size());
      for (size_t i = 0; i < count; ++i) {
        if (mr->inverseBindPoses[i] != Mat4(1.0f)) {
          skel->inverseBindMatrices[i] = mr->inverseBindPoses[i];
        }
      }
    }
  }

  std::map<std::string, int> texNameToIdx;
  int texSlot = 0;
  for (auto& mat : g.manifest.materials) {
    if (mat.albedoTexture.empty()) continue;
    if (texNameToIdx.count(mat.albedoTexture)) continue;
    if (texSlot < static_cast<int>(g.gpuTextures.size()) && g.gpuTextures[texSlot].Valid()) {
      texNameToIdx[mat.albedoTexture] = texSlot++;
    }
  }

  for (size_t i = 0; i < g.materials.size(); ++i) {
    const auto& albedo = g.manifest.materials[i].albedoTexture;
    if (albedo.empty()) continue;
    auto it = texNameToIdx.find(albedo);
    if (it != texNameToIdx.end() && it->second < static_cast<int>(g.gpuTextures.size())) {
      g.materials[i].setTexture(0, g.gpuTextures[it->second]);
      std::cout << "[Demo]   Material[" << i << "] bound to texture: " << albedo << std::endl;
    } else {
      std::cerr << "[Demo]   WARNING: Material[" << i << "] texture not found: " << albedo << std::endl;
    }
  }

  g.loaded = true;
  std::cout << "[Demo] Finalization complete." << std::endl;
}

static void loadAssets() {
#ifdef __WXGAME__
  std::string prefix = "package://resources/model/dragon/";
#else
  std::string prefix = "file://resources/model/dragon/";
#endif

  g.meshResList.clear();

  int total = 0;
  std::set<std::string> uniqueTex;
  for (auto& mat : g.manifest.materials)
    if (!mat.albedoTexture.empty()) uniqueTex.insert(mat.albedoTexture);

  total += static_cast<int>(g.manifest.meshes.size());
  total += 1;
  total += static_cast<int>(uniqueTex.size());

  g.barrier.reset();
  g.barrier.expect(total);
  g.barrier.onReady(onAllAssetsReady);

  std::cout << "[Demo] Barrier: expecting " << total << " resources" << std::endl;

  g.loader = std::make_unique<ModelLoader>(GetResourceSystem());

  if (!g.manifest.skeletonFile.empty()) {
    ModelRequest reqSkel;
    reqSkel.skeletonPath = prefix + g.manifest.skeletonFile;
    if (!g.manifest.animationFiles.empty())
      reqSkel.animationPaths = {prefix + g.manifest.animationFiles[0]};
    reqSkel.name = g.manifest.model + "_SkelAnim";
    g.loader->load(reqSkel, onResourceLoaded);
  } else {
    g.barrier.arrive();
  }

  for (size_t i = 0; i < g.manifest.meshes.size(); ++i) {
    ModelRequest req;
    req.meshPath = prefix + g.manifest.meshes[i].file;
    req.name = g.manifest.model + "_Mesh" + std::to_string(i);
    g.loader->load(req, onResourceLoaded);
  }

  std::set<std::string> loadedTexPaths;
  int texIdx = 0;
  for (auto& mat : g.manifest.materials) {
    if (mat.albedoTexture.empty()) continue;
    if (loadedTexPaths.count(mat.albedoTexture)) continue;
    loadedTexPaths.insert(mat.albedoTexture);

    int idx = texIdx++;
    std::string texPath = prefix + mat.albedoTexture;
    AcquireTexture(texPath, [idx](const auto& r) { onTextureLoaded(idx, r); });
  }

  g.materials.clear();
  for (size_t i = 0; i < g.manifest.materials.size(); ++i) {
    const auto& matInfo = g.manifest.materials[i];
    Material mat = CreateInstancedSkinnedMaterial();

    if (matInfo.alphaMode == "BLEND" || matInfo.alphaMode == "MASK") {
      mat.state.blend       = BlendMode::Alpha;
      mat.state.depth_write = false;
      mat.renderQueue       = RenderQueue::Transparent;
    }

    if (matInfo.doubleSided) {
      mat.state.cull = CullFace::None;
    }

    mat.passIndex = 1;
    g.materials.push_back(mat);

    std::cout << "[Demo] Material[" << i << "] " << matInfo.name
              << " alpha=" << matInfo.alphaMode
              << " tex=" << matInfo.albedoTexture << std::endl;
  }
}

// =========================================================================
//  Grass — manifest loading, asset loading, instance generation
// =========================================================================

static constexpr int   kGrassCount  = 150;
static constexpr float kGrassRadius = 6.0f;
static constexpr float kGrassScale  = 1.0f;  // Adjust based on actual mesh size

static void loadGrassManifest(const std::string& path) {
  g.grass.manifestLoaded = false;
  g.grass.manifestError.clear();
  g.grass.manifest = ModelManifest{};

#ifdef __WXGAME__
  auto& vfs = VirtualFileSystem::Instance();
  vfs.read(path, [path](const uint8_t* data, size_t size, bool success) {
      if (!success || !data || size == 0) {
          g.grass.manifestError = "VFS read failed";
          g.grass.manifestLoaded = true;
          return;
      }
      std::string jsonStr(reinterpret_cast<const char*>(data), size);
      try {
          json j = json::parse(jsonStr);
          g.grass.manifest.model    = j.value("model", "");
          g.grass.manifest.basePath = path.substr(0, path.find_last_of("/\\"));
          if (j.contains("meshes") && j["meshes"].is_array()) {
              for (const auto& m : j["meshes"]) {
                  MeshEntry me;
                  me.file = m.value("file", "");
                  me.materialIndex = m.value("material", -1);
                  me.hasTangents   = m.value("hasTangents", false);
                  me.hasSkinning   = m.value("hasSkinning", false);
                  g.grass.manifest.meshes.push_back(me);
              }
          }
          if (j.contains("materials") && j["materials"].is_array()) {
              for (const auto& m : j["materials"]) {
                  g.grass.manifest.materials.push_back(parseMaterialEntry(m));
              }
          }
      } catch (const std::exception& e) {
          g.grass.manifestError = e.what();
      }
      g.grass.manifestLoaded = true;
  });
#else
  std::ifstream file(path);
  if (!file.is_open()) {
      g.grass.manifestError  = "File not found";
      g.grass.manifestLoaded = true;
      return;
  }
  try {
      json j;
      file >> j;
      g.grass.manifest.model    = j.value("model", "");
      g.grass.manifest.basePath = path.substr(0, path.find_last_of("/\\"));
      if (j.contains("meshes") && j["meshes"].is_array()) {
          for (const auto& m : j["meshes"]) {
              MeshEntry me;
              me.file = m.value("file", "");
              me.materialIndex = m.value("material", -1);
              me.hasTangents   = m.value("hasTangents", false);
              me.hasSkinning   = m.value("hasSkinning", false);
              g.grass.manifest.meshes.push_back(me);
          }
      }
      if (j.contains("materials") && j["materials"].is_array()) {
          for (const auto& m : j["materials"]) {
              g.grass.manifest.materials.push_back(parseMaterialEntry(m));
          }
      }
  } catch (const std::exception& e) {
      g.grass.manifestError = e.what();
  }
  g.grass.manifestLoaded = true;
#endif
}

static void onGrassMeshLoaded(ModelResult result) {
  if (result.mesh.ready()) g.grass.meshResList.push_back(std::move(result.mesh));
  g.grass.barrier.arrive();
}

static void onGrassTextureLoaded(int index, const LoadResult<TextureData>& result) {
  if (result.success && result.data) {
      TexHandle tex = CreateTexture(*result.data);
      if (index >= static_cast<int>(g.grass.gpuTextures.size()))
          g.grass.gpuTextures.resize(index + 1);
      g.grass.gpuTextures[index] = tex;
  }
  g.grass.barrier.arrive();
}

static void onAllGrassAssetsReady() {
  g.grass.gpuMeshes.clear();
  for (auto& mr : g.grass.meshResList) {
      if (mr.ready()) g.grass.gpuMeshes.push_back(CreateMesh(*mr));
  }

  // Texture name → slot mapping
  std::map<std::string, int> texMap;
  int slot = 0;
  for (auto& mat : g.grass.manifest.materials) {
      if (mat.albedoTexture.empty()) continue;
      if (texMap.count(mat.albedoTexture)) continue;
      if (slot < static_cast<int>(g.grass.gpuTextures.size()) && g.grass.gpuTextures[slot].Valid())
          texMap[mat.albedoTexture] = slot++;
  }

  g.grass.materials.clear();
  for (size_t i = 0; i < g.grass.manifest.materials.size(); ++i) {
      const auto& mi = g.grass.manifest.materials[i];
      TexHandle tex;
      auto it = texMap.find(mi.albedoTexture);
      if (it != texMap.end()) tex = g.grass.gpuTextures[it->second];

      Material mat = CreateStaticInstancedMaterial(tex);
      mat.data.baseColor = Vec4(mi.baseColorFactor[0], mi.baseColorFactor[1],
                                mi.baseColorFactor[2], mi.baseColorFactor[3]);
      if (mi.alphaMode == "BLEND") {
          mat.state.blend       = BlendMode::Alpha;
          mat.state.depth_write = false;
          mat.renderQueue       = RenderQueue::Transparent;
      }
      float cutoff = (mi.alphaMode == "MASK") ? mi.alphaCutoff : 0.0f;
      mat.data.alphaCutoff = cutoff;
      if (mi.doubleSided) mat.state.cull = CullFace::None;
      mat.passIndex = 1;
      g.grass.materials.push_back(mat);
  }

  // Generate 200 random grass transforms scattered on the floor
  g.grass.transforms.clear();
  g.grass.transforms.reserve(kGrassCount);
  // Node transform is already baked into mesh vertices by aiProcess_PreTransformVertices.
  // Place directly on ground (y=0).
  static constexpr float kGrassYOffset = 0.0f;

  for (int i = 0; i < kGrassCount; ++i) {
      float angle  = static_cast<float>(rand()) / static_cast<float>(RAND_MAX) * 6.28318530718f;
      float radius = std::sqrt(static_cast<float>(rand()) / static_cast<float>(RAND_MAX)) * kGrassRadius;
      float x = std::cos(angle) * radius;
      float z = std::sin(angle) * radius;
      float rotY = 0.0f;
      float scale = kGrassScale * (0.8f + static_cast<float>(rand()) / static_cast<float>(RAND_MAX) * 0.4f);

      Mat4 m(1.0f);
      m = glm::translate(m, Vec3(x, kGrassYOffset, z));
      m = glm::scale(m, Vec3(scale));
      g.grass.transforms.push_back(m);
  }

  g.grass.loaded = true;
  std::cout << "[Grass] Ready: " << g.grass.gpuMeshes.size()
            << " meshes, " << kGrassCount << " instances" << std::endl;
}

static void loadGrassAssets() {
#ifdef __WXGAME__
  std::string prefix = "package://resources/model/grass/";
#else
  std::string prefix = "file://resources/model/grass/";
#endif

  g.grass.meshResList.clear();

  std::set<std::string> uniqueTex;
  for (auto& mat : g.grass.manifest.materials)
      if (!mat.albedoTexture.empty()) uniqueTex.insert(mat.albedoTexture);

  int total = static_cast<int>(g.grass.manifest.meshes.size())
            + static_cast<int>(uniqueTex.size());

  g.grass.barrier.reset();
  g.grass.barrier.expect(total);
  g.grass.barrier.onReady(onAllGrassAssetsReady);

  g.grass.loader = std::make_unique<ModelLoader>(GetResourceSystem());
  for (size_t i = 0; i < g.grass.manifest.meshes.size(); ++i) {
      ModelRequest req;
      req.meshPath = prefix + g.grass.manifest.meshes[i].file;
      req.name     = "Grass_Mesh" + std::to_string(i);
      g.grass.loader->load(req, onGrassMeshLoaded);
  }

  std::set<std::string> loadedTex;
  int texIdx = 0;
  for (auto& mat : g.grass.manifest.materials) {
      if (mat.albedoTexture.empty() || loadedTex.count(mat.albedoTexture)) continue;
      loadedTex.insert(mat.albedoTexture);
      int idx = texIdx++;
      AcquireTexture(prefix + mat.albedoTexture,
                     [idx](const auto& r) { onGrassTextureLoaded(idx, r); });
  }
}

// =========================================================================
//  Instance spawning
// =========================================================================

static void spawnInstance() {
  if (g.instanceCount >= kMaxInstances) return;
  if (!g.loaded) return;

  Instance inst;

  float angle = static_cast<float>(rand()) / static_cast<float>(RAND_MAX) * 6.28318530718f;
  float radius = static_cast<float>(rand()) / static_cast<float>(RAND_MAX) * kSpawnRadius;
  inst.position = Vec3(std::cos(angle) * radius, 0.0f, std::sin(angle) * radius);
  inst.rotation = static_cast<float>(rand()) / static_cast<float>(RAND_MAX) * 6.28318530718f;
  inst.animOffset = static_cast<float>(rand()) / static_cast<float>(RAND_MAX) * 5.0f;

  inst.anim = std::make_unique<AnimationInstance>();
  inst.anim->setSkeleton(g.skelRes.get());
  inst.anim->play(g.animRes.get(), inst.animOffset);
  inst.anim->setLoop(true);

  g.instances.push_back(std::move(inst));
  g.instanceCount++;

  std::cout << "[Demo] Spawned #" << g.instanceCount << " at ("
            << inst.position.x << ", " << inst.position.z << ")" << std::endl;
}

// =========================================================================
//  Floor creation
// =========================================================================

static void createFloor() {
  MeshData floorMd = GenPlaneData(80.0f, 80.0f);
  floorMd.calculateNormals();
  g.floorMesh = CreateMesh(floorMd);
  g.floorMaterial = CreatePBRMaterial(TexHandle{});
  g.floorMaterial.passIndex = 1;
  g.floorMaterial.data.baseColor = Vec4(0.55f, 0.40f, 0.20f, 1.0f);

  MeshData cubeMd = GenCubeData(0.5f, 0.5f, 0.5f);
  cubeMd.calculateNormals();
  g.cubeMesh = CreateMesh(cubeMd);
  g.cubeMaterial = CreatePBRMaterial(TexHandle{});
  g.cubeMaterial.passIndex = 1;
  g.cubeMaterial.data.baseColor = Vec4(0.9f, 0.3f, 0.2f, 1.0f);

  g.shadowCasterMat.shader = AssembleShader(VariantPresets::StaticDepth);
  g.shadowCasterMat.passIndex = 0;

  // [Bloom Test] Create high-emissive cube (HDR values > 1.0 for bloom extraction)
  {
    MeshData bloomMd = GenCubeData(0.6f, 0.6f, 0.6f);
    bloomMd.calculateNormals();
    g.bloomCubeMesh = CreateMesh(bloomMd);

    g.bloomCubeMaterial = CreatePBRMaterial(TexHandle{});
    g.bloomCubeMaterial.passIndex = 1;
    g.bloomCubeMaterial.data.baseColor = Vec4(0.05f, 0.05f, 0.05f, 1.0f);  // Dark base
    g.bloomCubeMaterial.data.emissive = Vec3(3.0f, 1.5f, 0.3f);           // HDR emissive! (orange glow)
  }

  // Orbiting box
  {
    MeshData boxMd = GenCubeData(0.3f, 0.3f, 0.3f);
    boxMd.calculateNormals();
    g.orbitBoxMesh = CreateMesh(boxMd);
    g.orbitBoxMaterial = CreatePBRMaterial(TexHandle{});
    g.orbitBoxMaterial.passIndex = 1;
    g.orbitBoxMaterial.data.baseColor = Vec4(0.2f, 0.5f, 1.0f, 1.0f);
    g.orbitBoxMaterial.data.emissive = Vec3(0.3f, 0.6f, 1.5f);
  }

  // Blue marker cube at first emitter position (x=-6)
  {
    MeshData md = GenCubeData(0.5f, 0.5f, 0.5f);
    md.calculateNormals();
    g.markerMesh = CreateMesh(md);
    g.markerMaterial = CreatePBRMaterial(TexHandle{});
    g.markerMaterial.passIndex = 1;
    g.markerMaterial.data.baseColor = Vec4(0.1f, 0.3f, 1.0f, 1.0f);
    g.markerMaterial.data.emissive = Vec3(0.2f, 0.5f, 2.0f);
  }

  // Trail particle emitter (fluid trail behind the orbiting box)
  {
    GPUParticleSystem::Config config;
    config.maxParticles = 4096;
    config.additiveBlend = true;
    config.emitterShape = EmitterShape::Point;
    g.trailEmitter = CreateEmitter(config);
    {
      ParticleEmitterData params = DefaultParticleEmitterData();
      params.emitterPos = Vec3(0.0f);
      params.force = Vec3(0.0f, 0.3f, 0.0f);
      params.lifeMin = 0.3f;
      params.lifeMax = 0.8f;
      params.velocityMin = 0.1f;
      params.velocityMax = 0.4f;
      params.sizeStart = 0.25f;
      params.sizeEnd = 0.02f;
      params.colorStart = Vec4(0.3f, 0.7f, 1.0f, 0.9f);
      params.colorEnd = Vec4(0.05f, 0.15f, 0.6f, 0.0f);
      SetEmitterParams(g.trailEmitter, params);

      ParticleParamCurve sizeCurve;
      sizeCurve.keys = {0.0f, 0.1f, 0.4f, 1.0f};
      sizeCurve.values = {1.0f, 0.8f, 0.3f, 0.0f};
      ParticleParamCurve velCurve;
      velCurve.keys = {0.0f, 0.5f, 1.0f};
      velCurve.values = {1.0f, 0.3f, 0.0f};
      ParticleParamGradient colorGradient;
      colorGradient.keys = {0.0f, 0.2f, 0.6f, 1.0f};
      colorGradient.colors = {
        Vec4(0.5f, 0.9f, 1.0f, 1.0f),
        Vec4(0.2f, 0.5f, 1.0f, 0.7f),
        Vec4(0.1f, 0.2f, 0.8f, 0.3f),
        Vec4(0.02f, 0.05f, 0.3f, 0.0f)
      };
      SetEmitterParamCurves(g.trailEmitter, sizeCurve, velCurve);
      SetEmitterColorGradient(g.trailEmitter, colorGradient);
      EnableEmitterParamTextures(g.trailEmitter, true);
      SetEmitterSimulationSpace(g.trailEmitter, SimulationSpace::World);
    }
  }

  std::cout << "[Demo] Floor + Cube + BloomCube + OrbitBox + Trail created" << std::endl;
}

// =========================================================================
//  HUD overlay
// =========================================================================

static void drawHUD() {
  float scale = 2.5f;
  float w = 120.0f * scale;
  float h = 50.0f * scale;
  DrawRect({10, 10, w, h}, Color{0, 0, 0, 180});

  float dt = Delta();
  float fps = (dt > 0.0f) ? 1.0f / dt : 0.0f;
  float barWidth = std::min(fps / 60.0f, 1.0f) * (w - 20.0f);

  uint8_t r = static_cast<uint8_t>((1.0f - std::min(fps / 60.0f, 1.0f)) * 255);
  uint8_t gv = static_cast<uint8_t>(std::min(fps / 60.0f, 1.0f) * 255);
  DrawRect({20, 20, barWidth, 8}, Color{r, gv, 50, 255});

  float instBar = static_cast<float>(g.instanceCount) / static_cast<float>(kMaxInstances) * (w - 20.0f);
  DrawRect({20, 32, instBar, 8}, Color{255, 165, 0, 255});

  const auto& stats = GetFrameStats();
  float dotSpacing = 4.0f;
  float dotY = 52.0f;
  float dotRadius = 1.5f;
  uint32_t maxDots = std::min(stats.drawCalls, 30u);
  for (uint32_t i = 0; i < maxDots; ++i) {
    float x = 20.0f + i * dotSpacing;
    DrawCircle(Vec2(x + dotRadius, dotY + dotRadius), dotRadius, Colors::Cyan, 12);
  }

  float triBar = std::min(static_cast<float>(stats.triangles) / 50000.0f, 1.0f) * (w - 20.0f);
  DrawRect({20, h - 12.0f, triBar, 6}, Color{100, 140, 255, 255});
}

static void drawShadowDebug() {
  float sx = 330.0f;
  float sy = 10.0f;
  float size = 180.0f;

  DrawRect({sx, sy, size + 4.0f, size + 4.0f}, Color{40, 0, 0, 240});

  if (IsCSMEnabled()) {
    RTHandle csmRT = GetCSMAtlasRT();
    TexHandle csmAtlas = GetRTColorTexture(csmRT);
    if (csmAtlas.Valid()) {
      DrawDepthDebug(csmAtlas, {sx + 2.0f, sy + 2.0f, size, size});
      float midX = sx + 2.0f + size / 2.0f;
      float midY = sy + 2.0f + size / 2.0f;
      DrawLine({midX, sy + 2.0f}, {midX, sy + 2.0f + size}, 2.0f, Color{255, 255, 0, 200});
      DrawLine({sx + 2.0f, midY}, {sx + 2.0f + size, midY}, 2.0f, Color{255, 255, 0, 200});
    } else {
      DrawRect({sx + 2.0f, sy + 2.0f, size, size}, Color{100, 0, 150, 255});
    }
  } else {
    DrawRect({sx + 2.0f, sy + 2.0f, size, size}, Color{60, 60, 60, 255});
    DrawRect({sx + 2.0f + size * 0.1f, sy + 2.0f + size * 0.4f, size * 0.8f, size * 0.2f}, Color{80, 80, 80, 255});
  }
}

// =========================================================================
//  Main loop
// =========================================================================

static void tick(float dt) {
  if (IsKeyDown("Escape")) {
    Quit();
    return;
  }

  // Initialize GPU particle emitters (once)
  static bool particlesCreated = false;
  if (!particlesCreated) {
    particlesCreated = true;

    {
      GPUParticleSystem::Config config;
      config.maxParticles = 2048;
      config.additiveBlend = true;
      config.emitterShape = EmitterShape::Point;
      g.fireEmitter = CreateEmitter(config);
      EmitterHandle h = g.fireEmitter;
      {
        ParticleEmitterData params = DefaultParticleEmitterData();
        params.emitterPos = Vec3(-6.0f, 0.5f, 0.0f);
        params.force = Vec3(0.0f, 2.0f, 0.0f);
        params.lifeMin = 0.8f; params.lifeMax = 1.5f;
        params.velocityMin = 2.0f; params.velocityMax = 4.0f;
        params.sizeStart = 0.2f; params.sizeEnd = 0.05f;
        params.colorStart = Vec4(1.0f, 0.8f, 0.2f, 1.0f);
        params.colorEnd = Vec4(1.0f, 0.2f, 0.0f, 0.0f);
        SetEmitterParams(h, params);
        SetEmitterDamping(h, 1.5f);
      }
    }

    // Emitter 2: Sphere - Magic sparkles (cyan, expanding) — emission rate controlled
    {
      GPUParticleSystem::Config config;
      config.maxParticles = 2048;
      config.additiveBlend = true;
      config.emitterShape = EmitterShape::Sphere;
      g.sparkleEmitter = CreateEmitter(config);
      EmitterHandle h = g.sparkleEmitter;
      {
        ParticleEmitterData params = DefaultParticleEmitterData();
        params.emitterPos = Vec3(-3.0f, 1.5f, 0.0f);
        params.emitterSize = Vec3(0.8f);
        params.force = Vec3(0.0f, -0.5f, 0.0f);
        params.lifeMin = 1.0f; params.lifeMax = 2.0f;
        params.velocityMin = 0.5f; params.velocityMax = 1.5f;
        params.sizeStart = 0.1f; params.sizeEnd = 0.02f;
        params.colorStart = Vec4(0.2f, 0.8f, 1.0f, 1.0f);
        params.colorEnd = Vec4(0.0f, 0.2f, 0.8f, 0.0f);
        SetEmitterParams(h, params);
        SetEmitterShape(h, EmitterShape::Sphere, Vec3(0.8f));
        SetEmitterEmissionRate(h, 30.0f);
      }
    }

    // Emitter 3: Box - Snow (white, falling)
    {
      GPUParticleSystem::Config config;
      config.maxParticles = 2048;
      config.additiveBlend = false;
      config.emitterShape = EmitterShape::Box;
      EmitterHandle h = CreateEmitter(config);
      {
        ParticleEmitterData params = DefaultParticleEmitterData();
        params.emitterPos = Vec3(0.0f, 3.0f, 0.0f);
        params.emitterSize = Vec3(4.0f, 0.5f, 4.0f);
        params.force = Vec3(0.0f, -3.0f, 0.0f);
        params.lifeMin = 2.0f; params.lifeMax = 4.0f;
        params.velocityMin = 0.5f; params.velocityMax = 1.0f;
        params.sizeStart = 0.08f; params.sizeEnd = 0.08f;
        params.colorStart = Vec4(0.9f, 0.95f, 1.0f, 0.8f);
        params.colorEnd = Vec4(0.9f, 0.95f, 1.0f, 0.0f);
        SetEmitterParams(h, params);
        SetEmitterShape(h, EmitterShape::Box, Vec3(4.0f, 0.5f, 4.0f));
      }
    }

    // Emitter 4: Cone - Fountain (blue, spraying up)
    {
      GPUParticleSystem::Config config;
      config.maxParticles = 2048;
      config.additiveBlend = true;
      config.emitterShape = EmitterShape::Cone;
      EmitterHandle h = CreateEmitter(config);
      {
        ParticleEmitterData params = DefaultParticleEmitterData();
        params.emitterPos = Vec3(3.0f, 0.0f, 0.0f);
        params.emitterSize = Vec3(0.5f, 3.0f, 0.5f);
        params.spreadAngle = 20.0f;
        params.force = Vec3(0.0f, -9.8f, 0.0f);
        params.lifeMin = 1.5f; params.lifeMax = 2.5f;
        params.velocityMin = 4.0f; params.velocityMax = 6.0f;
        params.sizeStart = 0.12f; params.sizeEnd = 0.04f;
        params.colorStart = Vec4(0.3f, 0.5f, 1.0f, 1.0f);
        params.colorEnd = Vec4(0.1f, 0.2f, 0.6f, 0.0f);
        SetEmitterParams(h, params);
        SetEmitterShape(h, EmitterShape::Cone, Vec3(0.5f, 3.0f, 0.5f));
      }
    }

    // Emitter 5: Point with param textures - Complex curve (purple, pulsing)
    {
      GPUParticleSystem::Config config;
      config.maxParticles = 2048;
      config.additiveBlend = true;
      config.emitterShape = EmitterShape::Point;
      EmitterHandle h = CreateEmitter(config);
      {
        ParticleEmitterData params = DefaultParticleEmitterData();
        params.emitterPos = Vec3(6.0f, 0.5f, 0.0f);
        params.force = Vec3(0.0f, 1.5f, 0.0f);
        params.lifeMin = 1.0f; params.lifeMax = 2.0f;
        params.velocityMin = 1.0f; params.velocityMax = 2.0f;
        params.sizeStart = 0.1f; params.sizeEnd = 0.2f;
        params.colorStart = Vec4(0.8f, 0.2f, 1.0f, 1.0f);
        params.colorEnd = Vec4(0.4f, 0.0f, 0.6f, 0.0f);
        SetEmitterParams(h, params);

        ParticleParamCurve sizeCurve;
        sizeCurve.keys = {0.0f, 0.2f, 0.5f, 0.8f, 1.0f};
        sizeCurve.values = {0.0f, 0.8f, 0.3f, 0.9f, 0.0f};
        ParticleParamCurve velCurve = ParticleParamCurve::Constant(1.0f);
        ParticleParamGradient colorGradient;
        colorGradient.keys = {0.0f, 0.3f, 0.6f, 1.0f};
        colorGradient.colors = {
          Vec4(1.0f, 0.5f, 1.0f, 1.0f),
          Vec4(0.6f, 0.2f, 1.0f, 0.8f),
          Vec4(0.3f, 0.0f, 0.8f, 0.4f),
          Vec4(0.1f, 0.0f, 0.3f, 0.0f)
        };
        SetEmitterParamCurves(h, sizeCurve, velCurve);
        SetEmitterColorGradient(h, colorGradient);
        EnableEmitterParamTextures(h, true);
      }
    }

    std::cout << "[Demo] Created 5 particle emitters (row: x=-6,-3,0,3,6)" << std::endl;
  }

  // Particle update is handled automatically by Renderer::endFrame()

  float biasStep = 0.0001f;
  float normalStep = 0.001f;
  bool biasChanged = false;
  bool normalChanged = false;

  static float keyCooldown = 0.0f;
  keyCooldown -= dt;
  
  if (keyCooldown <= 0.0f) {
    if (IsKeyDown("LeftBracket") || IsKeyDown("[")) {
      g.shadowBias = std::max(0.0f, g.shadowBias - biasStep);
      biasChanged = true;
      keyCooldown = 0.1f;
    }
    if (IsKeyDown("RightBracket") || IsKeyDown("]")) {
      g.shadowBias = std::min(0.01f, g.shadowBias + biasStep);
      biasChanged = true;
      keyCooldown = 0.1f;
    }
    if (IsKeyDown("Semicolon") || IsKeyDown(";")) {
      g.shadowNormalBias = std::max(0.0f, g.shadowNormalBias - normalStep);
      normalChanged = true;
      keyCooldown = 0.1f;
    }
    if (IsKeyDown("Quote") || IsKeyDown("'")) {
      g.shadowNormalBias = std::min(0.1f, g.shadowNormalBias + normalStep);
      normalChanged = true;
      keyCooldown = 0.1f;
    }
  }

  if (biasChanged || normalChanged) {
    std::cout << "[Shadow] Bias=" << g.shadowBias
              << " NormalBias=" << g.shadowNormalBias << std::endl;
  }

  static float pCooldown = 0.0f;
  static float bCooldown = 0.0f;
  static float lCooldown = 0.0f;
  pCooldown -= dt;
  bCooldown -= dt;
  lCooldown -= dt;
  if (pCooldown <= 0.0f && (IsKeyDown("P") || IsKeyDown("p"))) {
    g.firePaused = !g.firePaused;
    SetEmitterPaused(g.fireEmitter, g.firePaused);
    std::cout << "[P0] Fire emitter paused=" << g.firePaused << std::endl;
    pCooldown = 0.3f;
  }
  if (bCooldown <= 0.0f && (IsKeyDown("B") || IsKeyDown("b"))) {
    BurstEmitter(g.sparkleEmitter, 500);
    std::cout << "[P0] Sparkle burst 500 particles" << std::endl;
    bCooldown = 0.3f;
  }
  if (lCooldown <= 0.0f && (IsKeyDown("L") || IsKeyDown("l"))) {
    g.trailLocal = !g.trailLocal;
    SetEmitterSimulationSpace(g.trailEmitter,
        g.trailLocal ? SimulationSpace::Local : SimulationSpace::World);
    std::cout << "[P0] Trail emitter space="
              << (g.trailLocal ? "Local" : "World") << std::endl;
    lCooldown = 0.3f;
  }

  ProcessResources();
  if (g.loader) g.loader->update(dt);
  if (g.grass.loader) g.grass.loader->update(dt);

  if (!g.assetsStarted && g.manifestLoaded) {
    if (!g.manifestError.empty()) {
      std::cerr << "[Demo] Manifest error: " << g.manifestError << std::endl;
    } else {
      std::cout << "[Demo] Manifest loaded, starting asset loading..." << std::endl;
      loadAssets();
    }
    g.assetsStarted = true;
  }

  if (!g.grass.started && g.grass.manifestLoaded) {
    if (!g.grass.manifestError.empty()) {
      std::cerr << "[Grass] Manifest error: " << g.grass.manifestError << std::endl;
    } else {
      loadGrassAssets();
    }
    g.grass.started = true;
  }

  static int diagCounter = 0;
  if (++diagCounter % 60 == 1) {
    // std::cout << "[Demo] tick: loaded=" << g.loaded
    //           << ", barrier=" << g.barrier.arrived() << "/" << g.barrier.expected()
    //           << ", meshes=" << g.gpuMeshes.size()
    //           << ", instances=" << g.instanceCount
    //           << ", time=" << g.time
    //           << std::endl;
  }

  g.spawnTimer += dt;
  if (g.spawnTimer >= kSpawnInterval) {
    g.spawnTimer = 0.0f;
    spawnInstance();
  }

  for (auto& inst : g.instances) {
    if (inst.anim && inst.anim->valid()) {
      inst.anim->update(dt);
    }
  }

  float rotateSpeed = 0.003f;
  float moveSpeed   = 15.0f;
  int sw = ScreenW(), sh = ScreenH();

  int touchCount = GetTouchCount();

#ifdef __WXGAME__
  float panSpeed = 1.2f;
  float zoomSpeed = 0.01f;

  if (touchCount >= 2) {
    const auto& t0 = GetTouch(0);
    const auto& t1 = GetTouch(1);
    Vec2 p0(t0.x, t0.y), p1(t1.x, t1.y);
    float dist = glm::length(p1 - p0);
    Vec2 mid = (p0 + p1) * 0.5f;

    if (g.lastTouchDist > 0.0f) {
      g.camDist += (g.lastTouchDist - dist) * zoomSpeed;
      g.camDist = std::clamp(g.camDist, 0.5f, 20.0f);

      Vec2 delta = mid - g.lastTouchMid;
      Vec3 right = glm::normalize(glm::cross(
          Vec3(std::sin(g.camYaw), 0, std::cos(g.camYaw)), Vec3(0, 1, 0)));
      Vec3 up(0, 1, 0);
      g.camTarget -= right * (delta.x * panSpeed * g.camDist * 0.001f);
      g.camTarget += up * (delta.y * panSpeed * g.camDist * 0.001f);
    }
    g.lastTouchDist = dist;
    g.lastTouchMid = mid;
  } else {
    g.lastTouchDist = 0.0f;

    if (touchCount == 1) {
      const auto& t = GetTouch(0);
      Vec2 cur(t.x, t.y);
      if (!g.dragging) {
        g.dragging = true;
        g.dragStart = cur;
      } else {
        Vec2 delta = cur - g.dragStart;
        g.camYaw   += delta.x * rotateSpeed;
        g.camPitch += delta.y * rotateSpeed;
        g.camPitch = std::clamp(g.camPitch, -1.48f, 1.48f);
        g.dragStart = cur;
      }
    } else {
      g.dragging = false;
    }
  }

  float cyaw = std::cos(g.camYaw), syaw = std::sin(g.camYaw);
#else
  float mdx, mdy;
  GetMouseDelta(mdx, mdy);
  if (mdx != 0.0f || mdy != 0.0f) {
    g.camYaw   += mdx * rotateSpeed;
    g.camPitch += mdy * rotateSpeed;
    g.camPitch = std::clamp(g.camPitch, -1.45f, 1.45f);
  }

  float cyaw = std::cos(g.camYaw), syaw = std::sin(g.camYaw);
  float cpitch = std::cos(g.camPitch), spitch = std::sin(g.camPitch);
  Vec3 forward(syaw * cpitch, -spitch, -cyaw * cpitch);
  Vec3 right  (cyaw, 0.0f, syaw);
  Vec3 moveDir(0.0f);

  if (IsKeyDown("W") || IsKeyDown("w")) moveDir += forward;
  if (IsKeyDown("S") || IsKeyDown("s")) moveDir -= forward;
  if (IsKeyDown("A") || IsKeyDown("a")) moveDir -= right;
  if (IsKeyDown("D") || IsKeyDown("d")) moveDir += right;
  if (IsKeyDown("Q") || IsKeyDown("q")) moveDir += Vec3(0, 1, 0);
  if (IsKeyDown("E") || IsKeyDown("e")) moveDir -= Vec3(0, 1, 0);

  if (glm::length(moveDir) > 0.0001f) {
    moveDir = glm::normalize(moveDir);
    g.camTarget += moveDir * moveSpeed * dt;
  }
#endif

#ifdef __WXGAME__
  float cpitch = std::cos(g.camPitch), spitch = std::sin(g.camPitch);
  g.camera.position = g.camTarget + Vec3(syaw * cpitch, spitch, cyaw * cpitch) * g.camDist;
  g.camera.target = g.camTarget;
#else
  g.camera.position = g.camTarget;
  g.camera.target = g.camTarget + Vec3(syaw * cpitch, -spitch, -cyaw * cpitch);
#endif
  SetCamera(g.camera);  // CSM需要mainCamera3D来计算cascade视锥体

  bool canRender = g.cubeMesh.Valid() && g.floorMesh.Valid();

  bool grassReady = g.grass.loaded && !g.grass.gpuMeshes.empty();
  if (canRender || (g.loaded && !g.gpuMeshes.empty() && g.instanceCount > 0) || grassReady) {
    float aspect = (ScreenH() > 0) ? static_cast<float>(ScreenW()) / ScreenH() : 1.0f;

    // [CSM] 使用SetCSMLight替代SetShadowMap
    // CSM会自动根据lightDir计算级联矩阵，无需手动计算lightVP
    // lightDir是光源指向场景的方向（例如太阳从上方照射下来是(0, -1, 0)）
    Vec3 lightDir = glm::normalize(Vec3(-4.0f, -8.0f, -3.0f));  // 光源指向场景的方向
    SetCSMLight(lightDir);
    SetCSMBias(g.shadowBias, g.shadowNormalBias);

    if (canRender) {
      Mat4 cubeModel(1.0f);
      cubeModel = glm::translate(cubeModel, Vec3(-1.2f, 0.25f, 0.0f));
      cubeModel = glm::rotate(cubeModel, static_cast<float>(Time()) * 0.5f, Vec3(0.0f, 1.0f, 0.0f));
      Draw(g.cubeMesh, g.shadowCasterMat, cubeModel);
      Draw(g.cubeMesh, g.cubeMaterial, cubeModel);

      // Blue marker at first emitter position (x=-6)
      if (g.markerMesh.Valid()) {
        Mat4 markerModel(1.0f);
        markerModel = glm::translate(markerModel, Vec3(-6.0f, 0.25f, 0.0f));
        Draw(g.markerMesh, g.markerMaterial, markerModel);
      }

      // [Bloom Test] Draw high-emissive bloom cube
      if (g.bloomCubeMesh.Valid()) {
        Mat4 bloomModel(1.0f);
        bloomModel = glm::translate(bloomModel, Vec3(1.5f, 0.35f, -0.5f));
        bloomModel = glm::rotate(bloomModel, static_cast<float>(Time()) * -0.3f, Vec3(0.0f, 1.0f, 0.0f));
        Draw(g.bloomCubeMesh, g.shadowCasterMat, bloomModel);
        Draw(g.bloomCubeMesh, g.bloomCubeMaterial, bloomModel);
      }

      // Orbiting box with trail
      if (g.orbitBoxMesh.Valid()) {
        float t = static_cast<float>(Time());
        float radius = 2.0f;
        float speed = 0.8f;
        Vec3 orbitPos(radius * std::cos(t * speed),
                       1.0f + 0.3f * std::sin(t * speed * 1.7f),
                       radius * std::sin(t * speed));

        Mat4 orbitModel(1.0f);
        orbitModel = glm::translate(orbitModel, orbitPos);
        orbitModel = glm::rotate(orbitModel, t * 2.0f, Vec3(0.0f, 1.0f, 0.0f));
        Draw(g.orbitBoxMesh, g.shadowCasterMat, orbitModel);
        Draw(g.orbitBoxMesh, g.orbitBoxMaterial, orbitModel);

        SetEmitterPosition(g.trailEmitter, orbitPos);
      }
    }

    if (g.loaded && !g.gpuMeshes.empty() && g.instanceCount > 0) {
      g.transforms.clear();
      g.animPtrs.clear();
      g.transforms.reserve(g.instances.size());
      g.animPtrs.reserve(g.instances.size());

      for (const auto& inst : g.instances) {
        if (inst.anim && inst.anim->valid()) {
          Mat4 model = Mat4(1.0f);
          model = glm::translate(model, inst.position);
          model = glm::rotate(model, inst.rotation, Vec3(0.0f, 1.0f, 0.0f));
          model = glm::scale(model, Vec3(kModelScale));
          g.transforms.push_back(model);
          g.animPtrs.push_back(inst.anim.get());
        }
      }

      if (!g.transforms.empty()) {
        uint32_t count = static_cast<uint32_t>(g.transforms.size());
        for (size_t i = 0; i < g.gpuMeshes.size(); ++i) {
          auto& h = g.gpuMeshes[i];
          if (!h.Valid()) continue;

          int matIdx = g.manifest.meshes[i].materialIndex;
          Material& mat = (matIdx >= 0 && matIdx < static_cast<int>(g.materials.size()))
                            ? g.materials[matIdx]
                            : g.materials[0];

          DrawSkinnedInstancedShadow(h, g.transforms.data(),
                                     g.animPtrs.data(), count);

          DrawSkinnedInstanced(h, mat,
                               g.transforms.data(),
                               g.animPtrs.data(),
                               count);
        }
      }
    }

    // Draw static grass instances
    if (g.grass.loaded && !g.grass.gpuMeshes.empty() && !g.grass.transforms.empty()) {
      uint32_t grassCount = static_cast<uint32_t>(g.grass.transforms.size());
      for (size_t i = 0; i < g.grass.gpuMeshes.size(); ++i) {
        auto& h = g.grass.gpuMeshes[i];
        if (!h.Valid()) continue;
        int matIdx = (i < g.grass.manifest.meshes.size())
                     ? g.grass.manifest.meshes[i].materialIndex : 0;
        Material& mat = (matIdx >= 0 && matIdx < static_cast<int>(g.grass.materials.size()))
                        ? g.grass.materials[matIdx]
                        : g.grass.materials[0];

        // Pass 0: Shadow casting (depth-only, with alpha-test for foliage shape)
        // Build custom shadow material that discards transparent pixels
        Material shadowMat;
        shadowMat.shader = AssembleShader(VariantPresets::StaticInstancedShadowDepth);
        shadowMat.textures[0] = mat.textures[0];  // share albedo texture
        shadowMat.data.alphaCutoff = mat.data.alphaCutoff;
        shadowMat.state.cull = CullFace::Back;
        DrawStaticInstancedShadow(h, shadowMat, g.grass.transforms.data(), grassCount);

        // Pass 1: Forward rendering (lighting + shadow receiving)
        DrawStaticInstanced(h, mat, g.grass.transforms.data(), grassCount);
      }
    }

    if (g.floorMesh.Valid()) {
      Mat4 floorModel(1.0f);
      Draw(g.floorMesh, g.shadowCasterMat, floorModel);
      Draw(g.floorMesh, g.floorMaterial, floorModel);
    }

    drawHUD();
  }

  drawShadowDebug();
}

// =========================================================================
//  Entry point
// =========================================================================

int main(int, char*[]) {
  srand(static_cast<unsigned int>(time(nullptr)));

  // std::cout << "[Demo] === MAIN START ===" << std::endl;

  AppConfig cfg;
  cfg.title      = "Dragon Demo - Manifest-Driven";
  cfg.width      = 1280;
  cfg.height     = 720;
  cfg.clearColor = Color{5, 5, 13, 255};
  cfg.vsync      = true;

  // std::cout << "[Demo] Calling Init()..." << std::endl;
  if (!Init(cfg)) {
    std::cerr << "Failed to initialize Spt3D" << std::endl;
    return -1;
  }
  // std::cout << "[Demo] Init() completed successfully" << std::endl;

  SetMouseLock(true);

#ifdef __WXGAME__
  std::string manifestPath = "package://resources/model/dragon/DragonSD_01.manifest.json";
#else
  std::string manifestPath = "resources/model/dragon/DragonSD_01.manifest.json";
#endif

  std::cout << "[Demo] Loading manifest (async): " << manifestPath << std::endl;
  loadManifest(manifestPath);

#ifdef __WXGAME__
  std::string grassManifestPath = "package://resources/model/grass/Grass.manifest.json";
#else
  std::string grassManifestPath = "resources/model/grass/Grass.manifest.json";
#endif
  std::cout << "[Grass] Loading manifest: " << grassManifestPath << std::endl;
  loadGrassManifest(grassManifestPath);

#ifndef __WXGAME__
  g.camTarget = Vec3(-0.5f, 0.75f, 1.25f);
  g.camera.position  = g.camTarget;
  g.camera.target    = g.camTarget + Vec3(std::sin(g.camYaw) * std::cos(g.camPitch),
                                        -std::sin(g.camPitch),
                                        -std::cos(g.camYaw) * std::cos(g.camPitch));
#else
  g.camera.position  = g.camTarget + Vec3(std::sin(g.camYaw) * std::cos(g.camPitch),
                                        std::sin(g.camPitch),
                                        std::cos(g.camYaw) * std::cos(g.camPitch)) * g.camDist;
  g.camera.target    = g.camTarget;
#endif
  g.camera.up        = Vec3(0.0f, 1.0f, 0.0f);
  g.camera.fov       = 60.0f;
  g.camera.near_clip = 0.3f;
  g.camera.far_clip  = 1000.0f;

  // [CSM] 配置级联阴影贴图
  CSMConfig csmConfig;
  csmConfig.cascadeCount      = 4;           // 4级级联
  csmConfig.cascadeResolution = 1024;        // 每级1024 → atlas 2048x2048
  csmConfig.maxShadowDistance = 50.0f;        // 最大阴影距离
  csmConfig.splitLambda       = 0.75f;        // PSSM混合参数
  csmConfig.depthBias         = 0.002f;
  csmConfig.normalBias        = 0.04f;
  csmConfig.stabilize         = true;         // texel snapping

  // [CSM] 使用SetupCSMPipeline替代ShadowForwardOverlay
  // 内部会自动创建atlas RT并设置pipeline
  SetupCSMPipeline(csmConfig, cfg.clearColor);

  // [PostFX Phase 2+3] 启用 Tone Mapping + Vignette + Bloom
  SetPostFXActive(true);
  SetPostFXEnabled(PostFXType::ToneMap, true);
  SetPostFXEnabled(PostFXType::Vignette, true);
  SetPostFXEnabled(PostFXType::FilmGrain, true);
  SetPostFXEnabled(PostFXType::ColorGrade, true);

  // [Phase 3] Enable Bloom (泛光效果)
  EnableBloom(0.9f, 1.0f, 4);  // threshold=0.9 — only captures HDR emissive (lum>1.0 linear); 0.5 was too low and captured all lit surfaces

  // [Phase 4] Enable FXAA (抗锯齿)
  SetPostFXEnabled(PostFXType::FXAA, true);

  auto& pfx = GetPostFXParams();
  pfx.toneMapMode = 0;       // ACES (0=ACES, 1=Reinhard, 2=Uncharted2)
  pfx.exposure = 1.2f;
  pfx.vignetteIntensity = 0.3f;
  pfx.vignetteSmoothness = 0.4f;
  pfx.grainIntensity = 0.08f;
  pfx.grainSize = 2.5f;
  pfx.brightness = 0.02f;
  pfx.contrast = 1.1f;
  pfx.saturation = 1.15f;
  pfx.colorBalance = Vec3(1.0f, 0.95f, 0.9f);

  createFloor();

  // Load skybox texture
  std::cout << "[Demo] Loading skybox texture..." << std::endl;
#ifdef __WXGAME__
  AcquireTexture("package://resources/skybox/sky_119_cubemap/sky_119_2k.png", 
#else
  AcquireTexture("file://resources/skybox/sky_119_cubemap/sky_119_2k.png", 
#endif
    [](const LoadResult<TextureData>& result) {
      if (result.success && result.data) {
        g.skyboxTex = CreateTexture(*result.data);
        SetSkyboxTexture(g.skyboxTex);
        SetSkyboxIntensity(1.0f);
        SetSkyboxEnabled(true);
        g.skyboxLoaded = true;
        std::cout << "[Demo] Skybox texture loaded: " 
                  << result.data->width << "x" << result.data->height << std::endl;
      } else {
        std::cerr << "[Demo] Failed to load skybox texture" << std::endl;
      }
    });

  // 设置2D overlay pass的相机
  Pipeline pipe = GetPipeline();
  pipe.pass(1).setCamera(&g.camera);
  pipe.pass(3).setCamera(&g.uiCamera);
  SetPipeline(pipe);
  Set2DPassIndex(3);

  std::cout << "[Demo] Starting main loop (manifest loading async)..." << std::endl;
  Run(tick);

  for (auto& h : g.gpuMeshes) { if (h.Valid()) DestroyMesh(h); }
  for (auto& t : g.gpuTextures) { if (t.Valid()) DestroyTexture(t); }
  if (g.floorMesh.Valid()) DestroyMesh(g.floorMesh);
  if (g.cubeMesh.Valid()) DestroyMesh(g.cubeMesh);
  if (g.bloomCubeMesh.Valid()) DestroyMesh(g.bloomCubeMesh);
  if (g.orbitBoxMesh.Valid()) DestroyMesh(g.orbitBoxMesh);
  if (g.markerMesh.Valid()) DestroyMesh(g.markerMesh);
  if (g.skyboxTex.Valid()) DestroyTexture(g.skyboxTex);
  // [CSM] 不再需要手动销毁shadowRT（由引擎管理）

  for (auto& inst : g.instances) {
    if (inst.anim) {
      inst.anim->stop();
      inst.anim->setSkeleton(nullptr);
    }
  }
  g.instances.clear();

  g.meshResList.clear();
  g.skelRes.reset();
  g.animRes.reset();
  g.loader.reset();

  Shutdown();
  return 0;
}
