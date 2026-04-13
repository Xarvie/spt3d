#pragma once

#include "../Handle.h"
#include "../Types.h"
#include "Material.h"

#include <memory>

namespace spt3d {

class GPUDevice;

struct SkyboxConfig {
    float intensity = 1.0f;
    float rotation = 0.0f;
    bool  enabled = true;
};

class Skybox {
public:
    Skybox();
    ~Skybox();

    Skybox(const Skybox&) = delete;
    Skybox& operator=(const Skybox&) = delete;

    bool init(GPUDevice* gpu);
    void shutdown();

    void setTexture(TexHandle tex);
    TexHandle texture() const { return m_texture; }

    void setIntensity(float intensity);
    float intensity() const { return m_config.intensity; }

    void setRotation(float radians);
    float rotation() const { return m_config.rotation; }

    void setEnabled(bool enabled);
    bool enabled() const { return m_config.enabled; }

    void setConfig(const SkyboxConfig& config);
    const SkyboxConfig& config() const { return m_config; }

    void draw(const Mat4& viewProj, const Vec3& cameraPos);

    bool isReady() const { return m_initialized && m_mesh.Valid() && m_shader.Valid(); }

private:
    GPUDevice*     m_gpu = nullptr;
    MeshHandle     m_mesh;
    ShaderHandle   m_shader;
    TexHandle      m_texture;
    SkyboxConfig   m_config;
    bool           m_initialized = false;
};

}
