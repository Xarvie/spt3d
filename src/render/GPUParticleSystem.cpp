#include "GPUParticleSystem.h"
#include "GPUParticleData.h"
#include "UBOLayouts.h"
#include "ShaderDesc.h"
#include "../Types.h"

#ifdef __EMSCRIPTEN__
#include <GLES3/gl3.h>
#else
#include "../glad/glad.h"
#endif

#include <cmath>
#include <cstring>
#include <random>
#include <vector>

namespace spt3d {

// =========================================================================
//  Shader sources
// =========================================================================

namespace {

// -------------------------------------------------------------------------
//  Update vertex shader — Transform Feedback, no rasterisation
//
//  Emitter data comes from UBOSlot::ParticleData (binding 4).
//  Param textures (slots 1-3) are sampled only when useParamTex != 0.
//
//  Shape spawn logic:
//    0 = Point  : spawn at emitterPos
//    1 = Sphere : uniform volume, radius = emitterSize.x
//    2 = Box    : uniform volume, half-extents = emitterSize * 0.5
//    3 = Cone   : spawn at emitterPos, velocity within spreadAngle of +Y
// -------------------------------------------------------------------------

const char* kUpdateVS = R"(#version 300 es
precision highp float;

layout(location = 0) in vec4 i_posLife;
layout(location = 1) in vec4 i_velMaxLife;
layout(location = 2) in vec4 i_color;
layout(location = 3) in vec4 i_sizeRotSeed;

out vec4 o_posLife;
out vec4 o_velMaxLife;
out vec4 o_color;
out vec4 o_sizeRotSeed;

layout(std140) uniform ParticleEmitterData {
    vec3  u_emitterPos;   float u_dt;
    float u_lifeMin;      float u_lifeMax;    float u_spreadAngle;  uint u_emitterShape;
    vec3  u_force;        float u_velocityMin;
    vec3  u_emitterSize;  float u_velocityMax;
    vec4  u_colorStart;
    vec4  u_colorEnd;
    float u_sizeStart;    float u_sizeEnd;    float u_time;  uint u_useParamTex;
    float u_damping;      float u_emissionRate; float u_emissionAccum; uint u_flags;
    vec3  u_prevEmitterPos; uint u_burstCount;
    uint  u_maxParticles;
};

#define FLAG_PAUSED   1u
#define FLAG_LOCAL    2u
#define FLAG_BURST    4u

uniform sampler2D u_paramTex;       // slot 1 — RGBA8 256×2: R=size, G=velocity, BA=gradient

uint pcg(uint v) {
    uint state = v * 747796405u + 2891336453u;
    uint word  = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float randPcg(uint seed) {
    return float(pcg(seed)) / 4294967295.0;
}

uint makeSeed(uint vid, float seed, float time, uint idx) {
    uint s = floatBitsToUint(seed);
    uint t = floatBitsToUint(fract(time * 0.037));
    return pcg(vid + s * 3u + t * 7u + idx * 13u);
}

void main() {
    vec3  i_pos     = i_posLife.xyz;
    float i_life    = i_posLife.w;
    vec3  i_vel     = i_velMaxLife.xyz;
    float i_maxLife = i_velMaxLife.w;
    float i_seed    = i_sizeRotSeed.z;

    float o_life = i_life - u_dt;
    vec3  o_pos;
    vec3  o_vel;
    float o_maxLife;
    vec4  o_col;
    float o_size;
    float o_rot;

    // --- P0-3: Pause ---
    if ((u_flags & FLAG_PAUSED) != 0u) {
        o_pos     = i_pos;
        o_vel     = i_vel;
        o_life    = i_life;
        o_maxLife = i_maxLife;
        o_col     = i_color;
        o_size    = i_sizeRotSeed.x;
        o_rot     = i_sizeRotSeed.y;
        o_posLife     = vec4(o_pos,  o_life);
        o_velMaxLife  = vec4(o_vel,  o_maxLife);
        o_color       = o_col;
        o_sizeRotSeed = vec4(o_size, o_rot, i_seed, 0.0);
        return;
    }

    // --- P0-5: Local space delta ---
    vec3 emitterDelta = u_emitterPos - u_prevEmitterPos;

    if (o_life <= 0.0) {
        bool shouldSpawn = true;
        if (u_emissionRate > 0.0 && u_burstCount == 0u) {
            uint vid = uint(gl_VertexID);
            float spawnProb = (u_emissionRate * u_dt) / float(u_maxParticles);
            float r = randPcg(makeSeed(vid, i_seed, u_time, 7u));
            shouldSpawn = (r < spawnProb);
        }
        if (u_burstCount > 0u) {
            uint vid = uint(gl_VertexID);
            float burstProb = float(u_burstCount) / float(u_maxParticles);
            float r = randPcg(makeSeed(vid, i_seed, u_time, 8u));
            shouldSpawn = (r < burstProb);
        }

        if (!shouldSpawn) {
            // Stay dead, don't respawn
            o_pos = i_pos;
            o_vel = vec3(0.0);
            o_life = -1.0;
            o_maxLife = 1.0;
            o_col = vec4(0.0);
            o_size = 0.0;
            o_rot = 0.0;
            o_posLife     = vec4(o_pos, o_life);
            o_velMaxLife  = vec4(o_vel,  o_maxLife);
            o_color       = o_col;
            o_sizeRotSeed = vec4(o_size, o_rot, i_seed, 0.0);
            return;
        }

        uint vid = uint(gl_VertexID);
        float ra = randPcg(makeSeed(vid, i_seed, u_time, 0u));
        float rb = randPcg(makeSeed(vid, i_seed, u_time, 1u));
        float rc = randPcg(makeSeed(vid, i_seed, u_time, 2u));
        float rd = randPcg(makeSeed(vid, i_seed, u_time, 3u));
        float re = randPcg(makeSeed(vid, i_seed, u_time, 4u));
        float rf = randPcg(makeSeed(vid, i_seed, u_time, 5u));
        float rg = randPcg(makeSeed(vid, i_seed, u_time, 6u));

        // Spawn position by emitter shape
        if (u_emitterShape == 0u) {
            o_pos = u_emitterPos;
        } else if (u_emitterShape == 1u) {
            vec3 dir = normalize(vec3(ra * 2.0 - 1.0, rb * 2.0 - 1.0, rc * 2.0 - 1.0));
            o_pos = u_emitterPos + dir * u_emitterSize.x * pow(rd, 0.333);
        } else if (u_emitterShape == 2u) {
            o_pos = u_emitterPos + vec3(ra * 2.0 - 1.0,
                                        rb * 2.0 - 1.0,
                                        rc * 2.0 - 1.0) * u_emitterSize * 0.5;
        } else {
            o_pos = u_emitterPos;
        }

        // Spawn velocity
        float speed = mix(u_velocityMin, u_velocityMax, rg);
        if (u_emitterShape == 3u) {
            float spreadRad = u_spreadAngle * 0.017453;
            float theta = rd * 6.28318;
            float phi   = re * spreadRad;
            o_vel = vec3(sin(phi) * cos(theta), cos(phi), sin(phi) * sin(theta)) * speed;
        } else {
            vec3 dir = vec3(ra * 2.0 - 1.0, rb * 2.0 - 1.0, rc * 2.0 - 1.0);
            float len = length(dir);
            if (len < 0.001) dir = vec3(0.0, 1.0, 0.0);
            else dir = dir / len;
            o_vel = dir * speed;
        }

        o_maxLife = mix(u_lifeMin, u_lifeMax, rf);
        o_life    = o_maxLife;
        o_size    = u_sizeStart;
        o_rot     = rd * 6.28318;
        o_col     = u_colorStart;

    } else {
        // --- Integrate ---
        float t = 1.0 - (o_life / i_maxLife);

        // --- P0-5: Local space ---
        if ((u_flags & FLAG_LOCAL) != 0u) {
            o_pos = i_pos + emitterDelta;
        } else {
            o_pos = i_pos;
        }

        vec3 raw_vel = i_vel + u_force * u_dt;

        // --- P0-4: Damping ---
        raw_vel *= max(0.0, 1.0 - u_damping * u_dt);

        o_maxLife = i_maxLife;
        o_rot     = i_sizeRotSeed.y + u_dt * 0.5;

        if (u_useParamTex != 0u) {
            vec4 p0 = texture(u_paramTex, vec2(t, 0.25));
            vec4 p1 = texture(u_paramTex, vec2(t, 0.75));
            float sizeMul = p0.r;
            float velMul  = p0.g;
            vec4  grad    = vec4(p0.b, p0.a, p1.r, p1.g);
            o_vel  = raw_vel;
            o_size = mix(u_sizeStart, u_sizeEnd, t) * sizeMul;
            o_col  = grad;
            o_pos  = o_pos + raw_vel * velMul * u_dt;
        } else {
            o_vel  = raw_vel;
            o_size = mix(u_sizeStart, u_sizeEnd, t);
            o_col  = mix(u_colorStart, u_colorEnd, t);
            o_pos  = o_pos + raw_vel * u_dt;
        }
    }

    o_posLife     = vec4(o_pos,  o_life);
    o_velMaxLife  = vec4(o_vel,  o_maxLife);
    o_color       = o_col;
    o_sizeRotSeed = vec4(o_size, o_rot, i_seed, 0.0);
}
)";

// Dummy FS — rasterizer discard is always active during update, never runs.
const char* kUpdateFS = R"(#version 300 es
precision highp float;
out vec4 fragColor;
void main() { fragColor = vec4(0.0); }
)";

// -------------------------------------------------------------------------
//  Render vertex shader — billboard instanced draw
//
//  location 0 : a_quadPos    (vec2, per-vertex, from quadVBO via VAO)
//  location 1 : i_posLife    (vec4, per-instance)
//  location 2 : i_velMaxLife (vec4, per-instance)
//  location 3 : i_color      (vec4, per-instance)
//  location 4 : i_sizeRotSeed(vec4, per-instance)
//
//  u_viewProj comes from FrameData UBO (binding 0), bound by Renderer.
//  u_view is a regular uniform (one mat4 upload per render call).
// -------------------------------------------------------------------------

const char* kRenderVS = R"(#version 300 es
precision highp float;

layout(location = 0) in vec2 a_quadPos;
layout(location = 1) in vec4 i_posLife;
layout(location = 2) in vec4 i_velMaxLife;
layout(location = 3) in vec4 i_color;
layout(location = 4) in vec4 i_sizeRotSeed;

layout(std140) uniform FrameData {
    mat4 u_viewProj;
};

uniform mat4 u_view;

out vec4 v_color;
out vec2 v_uv;

void main() {
    float life = i_posLife.w;

    // Dead particles: push off-screen
    if (life <= 0.0) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        v_color = vec4(0.0);
        v_uv    = vec2(0.0);
        return;
    }

    vec3  worldPos = i_posLife.xyz;
    float size     = i_sizeRotSeed.x;
    float rot      = i_sizeRotSeed.y;

    // Camera-aligned axes from view matrix
    vec3 camRight = vec3(u_view[0][0], u_view[1][0], u_view[2][0]);
    vec3 camUp    = vec3(u_view[0][1], u_view[1][1], u_view[2][1]);

    float s = sin(rot);
    float c = cos(rot);
    vec2 rotPos = vec2(a_quadPos.x * c - a_quadPos.y * s,
                       a_quadPos.x * s + a_quadPos.y * c);

    worldPos += (camRight * rotPos.x + camUp * rotPos.y) * size;

    gl_Position = u_viewProj * vec4(worldPos, 1.0);
    v_color = i_color;
    v_uv    = a_quadPos + 0.5;
}
)";

const char* kRenderFS = R"(#version 300 es
precision highp float;

uniform sampler2D u_albedo;

in vec4 v_color;
in vec2 v_uv;

out vec4 fragColor;

void main() {
    vec4 tex = texture(u_albedo, v_uv);
    if (tex.a < 0.01) discard;
    fragColor = tex * v_color;
}
)";

// -------------------------------------------------------------------------
//  Shader helpers
// -------------------------------------------------------------------------

GLuint CompileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(s, 512, nullptr, log);
        Log(LogLvl::Error, "[GPUParticleSystem] Shader compile error: %s", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint LinkProgram(GLuint vs, GLuint fs) {
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    GLint ok;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(prog, 1024, nullptr, log);
        Log(LogLvl::Error, "[GPUParticleSystem] Program link error: %s", log);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

} // anonymous namespace

// =========================================================================
//  Lifecycle
// =========================================================================

GPUParticleSystem::GPUParticleSystem()  = default;
GPUParticleSystem::~GPUParticleSystem() { shutdown(); }

bool GPUParticleSystem::init(GPUDevice* gpu, const Config& config) {
    if (!gpu) return false;

    m_gpu           = gpu;
    m_maxParticles  = config.maxParticles;
    m_additiveBlend = config.additiveBlend;
    m_albedoTexture = config.albedoTexture;

    m_emitterData = DefaultParticleEmitterData();
    m_emitterData.emitterShape = static_cast<uint32_t>(config.emitterShape);
    m_emitterData.emitterSize  = config.emitterSize;

    if (!createBuffers())       return false;
    if (!createShaders())       return false;
    if (!createVAOs())          return false;
    if (!createParamTextures()) return false;

    m_emitterUBO = m_gpu->createUBO(sizeof(ParticleEmitterData));
    if (!m_emitterUBO.Valid()) {
        Log(LogLvl::Error, "[GPUParticleSystem] Failed to create emitter UBO");
        return false;
    }

    m_valid = true;
    return true;
}

void GPUParticleSystem::shutdown() {
    if (!m_gpu) return;

    if (m_updateProgram) { glDeleteProgram(m_updateProgram); m_updateProgram = 0; }
    if (m_renderProgram) { glDeleteProgram(m_renderProgram); m_renderProgram = 0; }

    if (m_emitterUBO.Valid())      { m_gpu->destroyUBO(m_emitterUBO);             m_emitterUBO      = {}; }
    if (m_paramTex.Valid())        { m_gpu->destroyTexture(m_paramTex);              m_paramTex        = {}; }

    if (m_tf)   { m_gpu->destroyTransformFeedback(m_tf); m_tf   = 0; }
    if (m_vboA) { m_gpu->destroyTFVBO(m_vboA);           m_vboA = 0; }
    if (m_vboB) { m_gpu->destroyTFVBO(m_vboB);           m_vboB = 0; }

    if (m_updateVAO) { glDeleteVertexArrays(1, &m_updateVAO); m_updateVAO = 0; }
    if (m_renderVAO) { glDeleteVertexArrays(1, &m_renderVAO); m_renderVAO = 0; }
    if (m_quadVBO)   { glDeleteBuffers(1, &m_quadVBO);         m_quadVBO   = 0; }

    m_valid   = false;
    m_viewLoc = -1;
    m_gpu     = nullptr;
}

// =========================================================================
//  Private initialisation helpers
// =========================================================================

bool GPUParticleSystem::createBuffers() {
    const uint32_t bufferSize = m_maxParticles * sizeof(GPUParticleData);

    std::vector<GPUParticleData> init(m_maxParticles);
    std::mt19937 rng(42);
    std::uniform_real_distribution<float> dist(0.0f, 1.0f);
    for (auto& p : init) {
        p.position = Vec3(0.0f);
        p.life     = -1.0f;   // dead on first frame → will respawn immediately
        p.velocity = Vec3(0.0f);
        p.maxLife  = 1.0f;
        p.color    = Vec4(1.0f);
        p.size     = 0.3f;
        p.rotation = 0.0f;
        p.seed     = dist(rng);
        p._pad     = 0.0f;
    }

    m_vboA = m_gpu->createTFVBO(bufferSize, init.data());
    m_vboB = m_gpu->createTFVBO(bufferSize, init.data());
    if (!m_vboA || !m_vboB) {
        Log(LogLvl::Error, "[GPUParticleSystem] Failed to create particle VBOs");
        return false;
    }

    m_tf = m_gpu->createTransformFeedback();
    if (!m_tf) {
        Log(LogLvl::Error, "[GPUParticleSystem] Failed to create Transform Feedback object");
        return false;
    }
    return true;
}

bool GPUParticleSystem::createShaders() {
    // --- Update program (Transform Feedback) ---
    {
        GLuint vs = CompileShader(GL_VERTEX_SHADER,   kUpdateVS);
        GLuint fs = CompileShader(GL_FRAGMENT_SHADER, kUpdateFS);
        if (!vs || !fs) { if (vs) glDeleteShader(vs); if (fs) glDeleteShader(fs); return false; }

        GLuint prog = glCreateProgram();
        glAttachShader(prog, vs);
        glAttachShader(prog, fs);

        const char* varyings[] = { "o_posLife", "o_velMaxLife", "o_color", "o_sizeRotSeed" };
        glTransformFeedbackVaryings(prog, 4, varyings, GL_INTERLEAVED_ATTRIBS);

        glLinkProgram(prog);
        glDeleteShader(vs);
        glDeleteShader(fs);

        GLint ok;
        glGetProgramiv(prog, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[1024]; glGetProgramInfoLog(prog, 1024, nullptr, log);
            Log(LogLvl::Error, "[GPUParticleSystem] Update program link error: %s", log);
            glDeleteProgram(prog);
            return false;
        }
        m_updateProgram = prog;

        // Bind ParticleEmitterData UBO block to slot 4
        GLuint blockIdx = glGetUniformBlockIndex(m_updateProgram, "ParticleEmitterData");
        if (blockIdx != GL_INVALID_INDEX)
            glUniformBlockBinding(m_updateProgram, blockIdx,
                                  static_cast<GLuint>(UBOSlot::ParticleData));

        glUseProgram(m_updateProgram);
        GLint loc;
        loc = glGetUniformLocation(m_updateProgram, "u_paramTex");
        if (loc >= 0) glUniform1i(loc, 1);
        glUseProgram(0);
    }

    // --- Render program ---
    {
        GLuint vs = CompileShader(GL_VERTEX_SHADER,   kRenderVS);
        GLuint fs = CompileShader(GL_FRAGMENT_SHADER, kRenderFS);
        if (!vs || !fs) { if (vs) glDeleteShader(vs); if (fs) glDeleteShader(fs); return false; }

        m_renderProgram = LinkProgram(vs, fs);
        glDeleteShader(vs);
        glDeleteShader(fs);
        if (!m_renderProgram) return false;

        // Bind FrameData UBO block to slot 0 (Renderer uploads this every pass)
        GLuint blockIdx = glGetUniformBlockIndex(m_renderProgram, "FrameData");
        if (blockIdx != GL_INVALID_INDEX)
            glUniformBlockBinding(m_renderProgram, blockIdx,
                                  static_cast<GLuint>(UBOSlot::FrameData));

        // Cache u_view location; set u_albedo slot once
        glUseProgram(m_renderProgram);
        m_viewLoc = glGetUniformLocation(m_renderProgram, "u_view");
        GLint albedoLoc = glGetUniformLocation(m_renderProgram, "u_albedo");
        if (albedoLoc >= 0) glUniform1i(albedoLoc, 0);
        glUseProgram(0);
    }

    return true;
}

bool GPUParticleSystem::createVAOs() {
    glGenVertexArrays(1, &m_updateVAO);
    glGenVertexArrays(1, &m_renderVAO);

    // Quad: two triangles as a TRIANGLE_STRIP, centred at origin
    static const float kQuadVerts[] = {
        -0.5f, -0.5f,
         0.5f, -0.5f,
        -0.5f,  0.5f,
         0.5f,  0.5f,
    };
    glGenBuffers(1, &m_quadVBO);
    glBindBuffer(GL_ARRAY_BUFFER, m_quadVBO);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kQuadVerts), kQuadVerts, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    // Bake quad vertices into renderVAO at location 0 (divisor = 0, per-vertex)
    glBindVertexArray(m_renderVAO);
    glBindBuffer(GL_ARRAY_BUFFER, m_quadVBO);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glVertexAttribDivisor(0, 0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);

    return true;
}

bool GPUParticleSystem::createParamTextures() {
    const uint32_t kW = 256;

    auto sizeData = bakeCurveRow(kW, ParticleParamCurve::Linear(0.0f, 1.0f));
    auto velData  = bakeCurveRow(kW, ParticleParamCurve::Constant(1.0f));

    std::vector<uint8_t> data(kW * 2 * 4, 0);
    for (uint32_t i = 0; i < kW; ++i) {
        data[i * 4 + 0] = sizeData[i];
        data[i * 4 + 1] = velData[i];
        data[i * 4 + 2] = 255;
        data[i * 4 + 3] = 255;
        data[(kW + i) * 4 + 0] = 255;
        data[(kW + i) * 4 + 1] = 255;
    }

    TexDesc desc;
    desc.width  = static_cast<int>(kW);
    desc.height = 2;
    desc.format = Fmt::RGBA8;
    desc.minFilter = Filter::Linear;
    desc.magFilter = Filter::Linear;
    desc.wrapS = Wrap::Clamp;
    desc.wrapT = Wrap::Clamp;
    desc.genMips = false;
    desc.pixels = data.data();

    m_paramTex = m_gpu->createTexture(desc);

    if (!m_paramTex.Valid()) {
        Log(LogLvl::Error, "[GPUParticleSystem] Failed to create param texture");
        return false;
    }
    return true;
}

// =========================================================================
//  Param texture baking helpers
// =========================================================================

std::vector<uint8_t> GPUParticleSystem::bakeCurveRow(uint32_t width, const ParticleParamCurve& curve) {
    std::vector<uint8_t> data(width);
    for (uint32_t i = 0; i < width; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(width - 1);
        data[i] = static_cast<uint8_t>(glm::clamp(curve.sample(t), 0.0f, 1.0f) * 255.0f);
    }
    return data;
}

void GPUParticleSystem::bakeParamTexture(const ParticleParamCurve& sizeCurve,
                                          const ParticleParamCurve& velocityCurve,
                                          const ParticleParamGradient& gradient) {
    const uint32_t kW = 256;
    auto sizeData = bakeCurveRow(kW, sizeCurve);
    auto velData  = bakeCurveRow(kW, velocityCurve);

    std::vector<uint8_t> data(kW * 2 * 4, 0);
    for (uint32_t i = 0; i < kW; ++i) {
        data[i * 4 + 0] = sizeData[i];
        data[i * 4 + 1] = velData[i];
    }

    for (uint32_t i = 0; i < kW; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kW - 1);
        Vec4 c = gradient.sample(t);
        data[i * 4 + 2] = static_cast<uint8_t>(glm::clamp(c.r, 0.0f, 1.0f) * 255.0f);
        data[i * 4 + 3] = static_cast<uint8_t>(glm::clamp(c.g, 0.0f, 1.0f) * 255.0f);
        data[(kW + i) * 4 + 0] = static_cast<uint8_t>(glm::clamp(c.b, 0.0f, 1.0f) * 255.0f);
        data[(kW + i) * 4 + 1] = static_cast<uint8_t>(glm::clamp(c.a, 0.0f, 1.0f) * 255.0f);
    }

    m_gpu->updateTexture(m_paramTex, 0, 0, static_cast<int>(kW), 2, data.data());
}

// =========================================================================
//  Configuration setters
// =========================================================================

void GPUParticleSystem::setEmitterParams(const ParticleEmitterData& params) {
    m_emitterData = params;
}

void GPUParticleSystem::setEmitterPosition(const Vec3& pos) {
    m_emitterData.emitterPos = pos;
}

void GPUParticleSystem::setForce(const Vec3& force) {
    m_emitterData.force = force;
}

void GPUParticleSystem::setTime(float time) {
    m_emitterData.time = time;
}

void GPUParticleSystem::setEmitterShape(EmitterShape shape, const Vec3& size) {
    m_emitterData.emitterShape = static_cast<uint32_t>(shape);
    m_emitterData.emitterSize  = size;
}

void GPUParticleSystem::setParamCurves(const ParticleParamCurve& sizeCurve,
                                        const ParticleParamCurve& velocityCurve) {
    m_sizeCurve     = sizeCurve;
    m_velocityCurve = velocityCurve;
    bakeParamTexture(m_sizeCurve, m_velocityCurve, m_colorGradient);
    m_emitterData.useParamTex = 1;
}

void GPUParticleSystem::setColorGradient(const ParticleParamGradient& gradient) {
    m_colorGradient = gradient;
    bakeParamTexture(m_sizeCurve, m_velocityCurve, m_colorGradient);
    m_emitterData.useParamTex = 1;
}

void GPUParticleSystem::enableParamTextures(bool enable) {
    m_emitterData.useParamTex = enable ? 1u : 0u;
}

void GPUParticleSystem::setDamping(float damping) {
    m_emitterData.damping = damping;
}

void GPUParticleSystem::setEmissionRate(float particlesPerSec) {
    m_emitterData.emissionRate = particlesPerSec;
}

void GPUParticleSystem::setSimulationSpace(SimulationSpace space) {
    if (space == SimulationSpace::Local)
        m_emitterData.flags |= 2u;
    else
        m_emitterData.flags &= ~2u;
}

void GPUParticleSystem::setPaused(bool paused) {
    if (paused)
        m_emitterData.flags |= 1u;
    else
        m_emitterData.flags &= ~1u;
}

void GPUParticleSystem::burst(uint32_t count) {
    m_emitterData.burstCount = count;
    m_emitterData.flags |= 4u;
}

// =========================================================================
//  Per-frame: update (Transform Feedback)
// =========================================================================

void GPUParticleSystem::update(float deltaTime) {
    if (!m_valid || !m_updateProgram) return;

    m_emitterData.deltaTime = deltaTime;
    m_emitterData.maxParticles = m_maxParticles;

    if (m_emitterData.emissionRate > 0.0f && (m_emitterData.flags & 1u) == 0u) {
        m_emitterData.emissionAccum += m_emitterData.emissionRate * deltaTime;
        uint32_t toEmit = static_cast<uint32_t>(m_emitterData.emissionAccum);
        if (toEmit > 0) {
            m_emitterData.emissionAccum -= static_cast<float>(toEmit);
            m_emitterData.burstCount += toEmit;
            m_emitterData.flags |= 4u;
        }
    }

    // Upload emitter parameters to UBO (binding 4)
    m_gpu->updateUBO(m_emitterUBO, 0, &m_emitterData, sizeof(ParticleEmitterData));
    m_gpu->bindUBO(m_emitterUBO, static_cast<uint8_t>(UBOSlot::ParticleData));

    const uint32_t readVBO  = (m_readIndex == 0) ? m_vboA : m_vboB;
    const uint32_t writeVBO = (m_readIndex == 0) ? m_vboB : m_vboA;

    glUseProgram(m_updateProgram);

    m_gpu->bindTexture(1, m_paramTex);

    // Set up input attributes from read VBO
    glBindVertexArray(m_updateVAO);
    glBindBuffer(GL_ARRAY_BUFFER, readVBO);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(GPUParticleData), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(GPUParticleData), (void*)16);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(GPUParticleData), (void*)32);
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(GPUParticleData), (void*)48);

    // Transform Feedback pass — output goes to write VBO
    m_gpu->bindTransformFeedback(m_tf);
    m_gpu->bindTFBuffer(writeVBO, 0);

    m_gpu->setRasterizerDiscard(true);
    m_gpu->beginTransformFeedback(GL_POINTS);
    m_gpu->drawPoints(m_maxParticles);
    m_gpu->endTransformFeedback();
    m_gpu->setRasterizerDiscard(false);

    m_gpu->unbindTransformFeedback();
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    glUseProgram(0);

    m_readIndex = 1 - m_readIndex;

    // Save current emitter position for next frame's local-space delta
    m_emitterData.prevEmitterPos = m_emitterData.emitterPos;

    // Decrement burst count after TF pass
    if (m_emitterData.burstCount > 0) {
        uint32_t est = std::min(m_emitterData.burstCount, m_maxParticles);
        m_emitterData.burstCount = (m_emitterData.burstCount > est)
                                   ? m_emitterData.burstCount - est : 0u;
        if (m_emitterData.burstCount == 0)
            m_emitterData.flags &= ~4u;
    }
}

// =========================================================================
//  Per-frame: render (instanced billboard draw)
//
//  Called from onPassEnd on the geometry pass. At this point:
//    - The correct sceneRT FBO is bound
//    - FrameData UBO (binding 0) is already uploaded by Renderer
// =========================================================================

void GPUParticleSystem::render(const Mat4& view) {
    if (!m_valid || !m_renderProgram) return;

    const uint32_t readVBO = (m_readIndex == 0) ? m_vboA : m_vboB;

    glUseProgram(m_renderProgram);

    // u_viewProj comes from FrameData UBO (binding 0), already bound by Renderer
    if (m_viewLoc >= 0)
        glUniformMatrix4fv(m_viewLoc, 1, GL_FALSE, &view[0][0]);

    // Albedo texture (slot 0, pre-assigned in createShaders)
    m_gpu->bindTexture(0, m_albedoTexture.Valid() ? m_albedoTexture
                                                  : m_gpu->getWhiteTexture());

    // Particle render state: alpha/additive blend, no depth write, no culling
    RenderState particleState;
    particleState.blend       = m_additiveBlend ? BlendMode::Additive : BlendMode::Alpha;
    particleState.depth_write = false;
    particleState.depth_test  = true;
    particleState.cull        = CullFace::None;
    m_gpu->applyState(particleState);

    // Instanced draw: location 0 = quad (from VAO), locations 1-4 = particle data
    m_gpu->drawParticlesInstanced(m_renderVAO, readVBO, m_maxParticles,
                                   sizeof(GPUParticleData));

    // Restore engine default render state
    m_gpu->applyState(RenderState{});

    glUseProgram(0);
}

} // namespace spt3d
