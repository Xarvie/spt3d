#include "Skybox.h"
#include "GPUDevice.h"
#include "ShaderDesc.h"
#include "../resource/MeshData.h"
#include "../resource/TextureData.h"

#include <cmath>
#include <glm/gtc/type_ptr.hpp>

namespace spt3d {

static const char* kSkyboxVS = R"(#version 300 es
precision highp float;

layout(location = 0) in vec3 a_position;

out vec3 v_dir;

layout(std140) uniform FrameData {
    mat4 u_viewProj;
};

uniform mat4 u_model;

void main() {
    v_dir = a_position;
    vec4 pos = u_viewProj * u_model * vec4(a_position, 1.0);
    gl_Position = pos.xyww;
}
)";

static const char* kSkyboxFS = R"(#version 300 es
precision highp float;
precision highp sampler2D;

in vec3 v_dir;

uniform sampler2D u_skybox;
uniform float u_intensity;
uniform float u_rotation;
uniform bool u_linearOutput;

out vec4 fragColor;

const float PI = 3.14159265359;

vec2 DirToEquirectangular(vec3 dir) {
    float theta = atan(dir.z, dir.x);
    float phi = asin(clamp(dir.y, -1.0, 1.0));
    float u = (theta + PI) / (2.0 * PI);
    float v = 1.0 - (phi + PI * 0.5) / PI;
    return vec2(u, v);
}

void main() {
    vec3 dir = normalize(v_dir);
    
    mat3 rotY = mat3(
        cos(u_rotation), 0.0, sin(u_rotation),
        0.0, 1.0, 0.0,
        -sin(u_rotation), 0.0, cos(u_rotation)
    );
    dir = rotY * dir;
    
    vec2 uv = DirToEquirectangular(dir);
    // Use textureLod to bypass mip selection — the atan discontinuity at the
    // longitude seam causes dFdx(u) ≈ 1.0, which would select the highest mip
    // level and create a flickering line artifact.
    vec3 color = textureLod(u_skybox, uv, 0.0).rgb;
    color *= u_intensity;
    
    if (!u_linearOutput) {
        color = pow(color, vec3(1.0 / 2.2));
    }
    
    fragColor = vec4(color, 1.0);
}
)";

static MeshData createSkyboxCube() {
    static const float vertices[] = {
        -1.0f,  1.0f, -1.0f,
        -1.0f, -1.0f, -1.0f,
         1.0f, -1.0f, -1.0f,
         1.0f,  1.0f, -1.0f,
        -1.0f, -1.0f,  1.0f,
        -1.0f,  1.0f,  1.0f,
         1.0f,  1.0f,  1.0f,
         1.0f, -1.0f,  1.0f,
        -1.0f,  1.0f,  1.0f,
        -1.0f,  1.0f, -1.0f,
         1.0f,  1.0f, -1.0f,
         1.0f,  1.0f,  1.0f,
        -1.0f, -1.0f, -1.0f,
        -1.0f, -1.0f,  1.0f,
         1.0f, -1.0f,  1.0f,
         1.0f, -1.0f, -1.0f,
        -1.0f, -1.0f,  1.0f,
        -1.0f,  1.0f,  1.0f,
        -1.0f,  1.0f, -1.0f,
        -1.0f, -1.0f, -1.0f,
         1.0f, -1.0f, -1.0f,
         1.0f,  1.0f, -1.0f,
         1.0f,  1.0f,  1.0f,
         1.0f, -1.0f,  1.0f,
    };
    
    static const uint16_t indices[] = {
        0, 2, 1,  0, 3, 2,       // z=-1 face: reversed for outward normal
        4, 6, 5,  4, 7, 6,       // z=+1 face: reversed for outward normal
        8, 10, 9,  8, 11, 10,    // y=+1 face: reversed for outward normal
        12, 14, 13,  12, 15, 14, // y=-1 face: reversed for outward normal
        16, 17, 18,  16, 18, 19, // x=-1 face: correct outward normal
        20, 21, 22,  20, 22, 23, // x=+1 face: correct outward normal
    };
    
    MeshData meshData;
    MeshBuilder builder;
    builder.useStaticMeshLayout();
    builder.positions(reinterpret_cast<const Vec3*>(vertices), 24);
    builder.indices(indices, 36);
    meshData = builder.build();
    
    return meshData;
}

Skybox::Skybox() = default;
Skybox::~Skybox() {
    if (m_initialized) {
        shutdown();
    }
}

bool Skybox::init(GPUDevice* gpu) {
    if (m_initialized) return true;
    
    m_gpu = gpu;
    
    MeshData cubeData = createSkyboxCube();
    m_mesh = gpu->createMesh(cubeData);
    if (!m_mesh.Valid()) {
        return false;
    }
    
    ShaderDesc shaderDesc;
    shaderDesc.name = "Skybox";
    shaderDesc.vertexSource = kSkyboxVS;
    shaderDesc.fragmentSource = kSkyboxFS;
    shaderDesc.uniforms.push_back({"u_model", UniformType::Mat4});
    shaderDesc.uniforms.push_back({"u_skybox", UniformType::Sampler2D});
    shaderDesc.uniforms.push_back({"u_intensity", UniformType::Float});
    shaderDesc.uniforms.push_back({"u_rotation", UniformType::Float});
    shaderDesc.uniforms.push_back({"u_linearOutput", UniformType::Int});
    
    m_shader = gpu->createShader(shaderDesc);
    if (!m_shader.Valid()) {
        gpu->destroyMesh(m_mesh);
        m_mesh = kNullMesh;
        return false;
    }
    
    m_initialized = true;
    return true;
}

void Skybox::shutdown() {
    if (!m_initialized) return;
    
    if (m_mesh.Valid()) {
        m_gpu->destroyMesh(m_mesh);
        m_mesh = kNullMesh;
    }
    if (m_shader.Valid()) {
        m_gpu->destroyShader(m_shader);
        m_shader = kNullShader;
    }
    
    m_texture = kNullTex;
    m_gpu = nullptr;
    m_initialized = false;
}

void Skybox::setTexture(TexHandle tex) {
    m_texture = tex;
}

void Skybox::setIntensity(float intensity) {
    m_config.intensity = intensity;
}

void Skybox::setRotation(float radians) {
    m_config.rotation = radians;
}

void Skybox::setEnabled(bool enabled) {
    m_config.enabled = enabled;
}

void Skybox::setConfig(const SkyboxConfig& config) {
    m_config = config;
}

void Skybox::draw(const Mat4& viewProj, const Vec3& cameraPos) {
    if (!isReady() || !m_config.enabled || !m_texture.Valid()) {
        return;
    }
    
    Mat4 model = Mat4(1.0f);
    model = glm::translate(model, cameraPos);
    
    m_gpu->bindShader(m_shader);
    m_gpu->setUniform(m_gpu->findUniform("u_model"), model);
    m_gpu->setUniform(m_gpu->findUniform("u_intensity"), m_config.intensity);
    m_gpu->setUniform(m_gpu->findUniform("u_rotation"), m_config.rotation);
    m_gpu->setUniform(m_gpu->findUniform("u_linearOutput"), 1);
    
    m_gpu->bindTexture(0, m_texture);
    m_gpu->setUniform(m_gpu->findUniform("u_skybox"), 0);
    
    RenderState state;
    state.blend = BlendMode::Disabled;
    state.cull = CullFace::Front;
    state.depth_test = true;
    state.depth_write = false;
    state.depth_func = DepthFunc::LEqual;
    m_gpu->applyState(state);
    
    m_gpu->draw(m_mesh, 0, 0);
}

}
