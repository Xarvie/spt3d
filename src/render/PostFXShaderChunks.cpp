// spt3d/src/render/PostFXShaderChunks.cpp — GLSL shader code for PostFX effects
#include "PostFXShaderChunks.h"

#define SPT3D_POSTFX_UBO_BLOCK \
    "layout(std140) uniform PostFXData {\n" \
    "    float exposure;              // HDR exposure multiplier\n" \
    "    float toneMapMode;           // 0=ACES, 1=Reinhard, 2=Uncharted2\n" \
    "    vec2  _pad0;\n" \
    "    vec4  bloomParams;           // x=threshold, y=intensity, z=radius, w=unused\n" \
    "    float vignetteIntensity;\n" \
    "    float vignetteSmoothness;\n" \
    "    vec2  _pad1;\n" \
    "    float brightness;\n" \
    "    float contrast;\n" \
    "    float saturation;\n" \
    "    float _pad2;\n" \
    "    vec4  colorBalance;          // rgb=tint, a=unused\n" \
    "    vec4  fxaaParams;            // x=spanMax, y=reduceMin, z=reduceMul, w=unused\n" \
    "    float grainIntensity;\n" \
    "    float grainSize;\n" \
    "    float time;\n" \
    "    float _pad3;\n" \
    "    vec4  screenParams;          // x=w, y=h, z=1/w, w=1/h\n" \
    "};\n"

namespace spt3d {

const char* const PostFXShaderChunks::kPostFXUBOBlock = SPT3D_POSTFX_UBO_BLOCK;

const char* const PostFXShaderChunks::kFullscreenVS =
    "#version 300 es\n"
    "precision highp float;\n"
    "\n"
    "out vec2 v_uv;\n"
    "\n"
    "void main() {\n"
    "    float x = float((gl_VertexID & 1) << 2);\n"
    "    float y = float((gl_VertexID & 2) << 1);\n"
    "    v_uv = vec2(x * 0.5, y * 0.5);\n"
    "    gl_Position = vec4(x - 1.0, y - 1.0, 0.0, 1.0);\n"
    "}\n";

// =========================================================================
//  Tone Mapping Functions
// =========================================================================

const char* const PostFXShaderChunks::kACESToneMap =
    "// ACES Filmic tone mapping (approximate)\n"
    "// Source: https://knarkowicz.wordpress.com/2016/03/29/high-dynamic-range-display-pipeline-baked/\n"
    "vec3 ACESFilm(vec3 x) {\n"
    "    float a = 2.51;\n"
    "    float b = 0.03;\n"
    "    float c = 2.43;\n"
    "    float d = 0.59;\n"
    "    float e = 0.14;\n"
    "    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);\n"
    "}\n";

const char* const PostFXShaderChunks::kReinhardToneMap =
    "// Reinhard tone mapping (simple, cheap)\n"
    "// Formula: color / (1 + color)\n"
    "vec3 Reinhard(vec3 x) {\n"
    "    return x / (1.0 + x);\n"
    "}\n";

const char* const PostFXShaderChunks::kUncharted2ToneMap =
    "// Uncharted 2 filmic tone mapping\n"
    "// Source: http://filmicworlds.com/blog/filmic-tone-mapping-operators/\n"
    "\n"
    "vec3 Uncharted2Partial(vec3 x) {\n"
    "    float A = 0.15;\n"
    "    float B = 0.50;\n"
    "    float C = 0.10;\n"
    "    float D = 0.20;\n"
    "    float E = 0.02;\n"
    "    float F = 0.30;\n"
    "    return ((x*(A*x+C*B)+D*E)/(x*(A*x+B)+D*F))-E/F;\n"
    "}\n"
    "\n"
    "vec3 Uncharted2(vec3 x) {\n"
    "    float exposureBias = 2.0;\n"
    "    vec3 curr = Uncharted2Partial(x * exposureBias);\n"
    "    vec3 whiteScale = 1.0 / Uncharted2Partial(vec3(11.2));\n"
    "    return curr * whiteScale;\n"
    "}\n";

// =========================================================================
//  Utility Functions
// =========================================================================

const char* const PostFXShaderChunks::kFilmGrainNoise =
    "// Animated noise for film grain effect\n"
    "// Uses sin-based hash for deterministic pseudo-randomness\n"
    "float FilmGrainNoise(vec2 uv, float time) {\n"
    "    return fract(sin(dot(uv + time, vec2(12.9898, 78.233))) * 43758.5453);\n"
    "}\n";

// =========================================================================
//  Fragment Shaders
// =========================================================================

const char* const PostFXShaderChunks::kCompositeFS =
    "#version 300 es\n"
    "precision highp float;\n"
    "precision highp sampler2D;\n"
    "\n"
    "in vec2 v_uv;\n"
    "\n"
    "uniform sampler2D u_sceneColor;\n"
    "\n"
    SPT3D_POSTFX_UBO_BLOCK
    "\n"
    "out vec4 fragColor;\n"
    "\n"
    "// ---- Tone Mapping Functions (inline for single-pass) ----\n"
    "\n"
    "vec3 ACESFilm(vec3 x) {\n"
    "    float a = 2.51;\n"
    "    float b = 0.03;\n"
    "    float c = 2.43;\n"
    "    float d = 0.59;\n"
    "    float e = 0.14;\n"
    "    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);\n"
    "}\n"
    "\n"
    "vec3 Reinhard(vec3 x) {\n"
    "    return x / (1.0 + x);\n"
    "}\n"
    "\n"
    "vec3 Uncharted2Partial(vec3 x) {\n"
    "    float A = 0.15;\n"
    "    float B = 0.50;\n"
    "    float C = 0.10;\n"
    "    float D = 0.20;\n"
    "    float E = 0.02;\n"
    "    float F = 0.30;\n"
    "    return ((x*(A*x+C*B)+D*E)/(x*(A*x+B)+D*F))-E/F;\n"
    "}\n"
    "\n"
    "vec3 Uncharted2(vec3 x) {\n"
    "    vec3 curr = Uncharted2Partial(x * 2.0);\n"
    "    vec3 whiteScale = 1.0 / Uncharted2Partial(vec3(11.2));\n"
    "    return curr * whiteScale;\n"
    "}\n"
    "\n"
    "// ---- Utility ----\n"
    "\n"
    "// PRECISION WARNING: 't' must be small (< ~100).\n"
    "// At large t (e.g. epoch seconds), sin(A + t) * 43758 loses float precision:\n"
    "// the UV variation in A becomes smaller than the float epsilon at scale t,\n"
    "// so all pixels map to the same quantized bucket => visible banding stripes.\n"
    "// Always supply app-relative accumulated time, never raw system clock time.\n"
    "float GrainNoise(vec2 uv, float t) {\n"
    "    return fract(sin(dot(uv * grainSize, vec2(12.9898, 78.233)) + t) * 43758.5453);\n"
    "}\n"
    "\n"
    "void main() {\n"
    "    vec3 color = texture(u_sceneColor, v_uv).rgb;\n"
    "\n"
    "    // 1. Tone mapping (select by toneMapMode: 0=ACES, 1=Reinhard, 2=Uncharted2)\n"
    "    color *= exposure;\n"
    "    if (toneMapMode < 0.5) {\n"
    "        color = ACESFilm(color);\n"
    "    } else if (toneMapMode < 1.5) {\n"
    "        color = Reinhard(color);\n"
    "    } else if (toneMapMode < 2.5) {\n"
    "        color = Uncharted2(color);\n"
    "    }\n"
    "    // else: no tone mapping (passthrough)\n"
    "\n"
    "    // 2. Color grading\n"
    "    color = (color - 0.5) * contrast + 0.5 + brightness;\n"
    "    float lum = dot(color, vec3(0.2126, 0.7152, 0.0722));\n"
    "    color = mix(vec3(lum), color, saturation);\n"
    "    color *= colorBalance.rgb;\n"
    "\n"
    "    // 3. Vignette\n"
    "    // uv in [-1,+1] screen space. dot(uv,uv):\n"
    "    //   0.0 = center,  1.0 = edge midpoints,  2.0 = corners\n"
    "    // No aspect-ratio correction — keeps vignette matching screen shape.\n"
    "    vec2 uv = v_uv * 2.0 - 1.0;\n"
    "    float vignette = 1.0 - vignetteIntensity *\n"
    "        smoothstep(1.0 - vignetteSmoothness, 1.0 + vignetteSmoothness, dot(uv, uv));\n"
    "    color *= vignette;\n"
    "\n"
    "    // 4. Film grain\n"
    "    float grain = GrainNoise(v_uv, time);\n"
    "    color += (grain - 0.5) * grainIntensity;\n"
    "\n"
    "    // 5. Clamp\n"
"    // NOTE: Output is linear. Gamma encoding depends on the destination RT:\n"
"    //   - If outputRT is sRGB framebuffer → hardware does linear→sRGB automatically.\n"
"    //   - If outputRT is non-sRGB RT     → caller must apply gamma separately.\n"
"    color = clamp(color, 0.0, 1.0);\n"
    "\n"
    "    // 6. Output with luma in alpha (for FXAA in Phase 4)\n"
    "    float lumaOut = dot(color, vec3(0.2126, 0.7152, 0.0722));\n"
    "    fragColor = vec4(color, lumaOut);\n"
    "}\n";

// =========================================================================
//  Bloom Shaders (Phase 3 — Dual-filter Kawase blur)
//
//  Reference: "Next Generation Post Processing in Call of Duty: Advanced Warfare"
//  by Jorge Jimenez (2014) — Dual-filter blur technique.
//
//  Key insight: Kawase blur can be used for BOTH downsample and upsample,
//  with different offsets, making it a true dual-filter approach.
// =========================================================================

const char* const PostFXShaderChunks::kBloomThresholdFS =
    "#version 300 es\n"
    "precision highp float;\n"
    "precision highp sampler2D;\n"
    "\n"
    "in vec2 v_uv;\n"
    "\n"
    "uniform sampler2D u_sceneColor;\n"
    "\n"
    SPT3D_POSTFX_UBO_BLOCK
    "\n"
    "out vec4 fragColor;\n"
    "\n"
    "// Soft knee threshold function for smooth bright pixel extraction\n"
    "vec3 SoftKnee(vec3 color, float threshold, float softness) {\n"
    "    float lum = dot(color, vec3(0.2126, 0.7152, 0.0722));\n"
    "    float knee = max(threshold - softness, 0.001);\n"
    "    float curve = smoothstep(knee, threshold, lum);\n"
    "    return color * curve;\n"
    "}\n"
    "\n"
    "void main() {\n"
    "    vec3 color = texture(u_sceneColor, v_uv).rgb;\n"
    "\n"
    "    // Extract bright pixels with soft knee\n"
    "    float threshold = bloomParams.x;\n"
    "    float softness   = 0.125;  // Fixed soft knee width\n"
    "    color = SoftKnee(color, threshold, softness);\n"
    "\n"
    "    fragColor = vec4(color, 1.0);\n"
    "}\n";

const char* const PostFXShaderChunks::kBloomDownsampleFS =
    "#version 300 es\n"
    "precision highp float;\n"
    "precision highp sampler2D;\n"
    "\n"
    "in vec2 v_uv;\n"
    "\n"
    "uniform sampler2D u_input;\n"
    "\n"
    SPT3D_POSTFX_UBO_BLOCK
    "\n"
    "out vec4 fragColor;\n"
    "\n"
    "// Kawase blur downsample: 4-tap filter at half-pixel offset\n"
    "// This combines downsampling and blurring in one pass.\n"
    "// Offset is tuned for downsample (larger spread).\n"
    "vec4 KawaseDownsample(sampler2D tex, vec2 uv, vec2 texelSize, float radius) {\n"
    "    vec4 sum = texture(tex, uv) * 4.0;\n"
    "    sum += texture(tex, uv + vec2( texelSize.x,  texelSize.y) * radius);\n"
    "    sum += texture(tex, uv + vec2(-texelSize.x,  texelSize.y) * radius);\n"
    "    sum += texture(tex, uv + vec2( texelSize.x, -texelSize.y) * radius);\n"
    "    sum += texture(tex, uv + vec2(-texelSize.x, -texelSize.y) * radius);\n"
    "    return sum / 8.0;\n"
    "}\n"
    "\n"
    "void main() {\n"
    "    vec2 texelSize = screenParams.zw;\n"
    "    float radius = bloomParams.z;\n"
    "\n"
    "    fragColor = KawaseDownsample(u_input, v_uv, texelSize, radius);\n"
    "}\n";

const char* const PostFXShaderChunks::kBloomUpsampleFS =
    "#version 300 es\n"
    "precision highp float;\n"
    "precision highp sampler2D;\n"
    "\n"
    "in vec2 v_uv;\n"
    "\n"
    "uniform sampler2D u_input;   // Current level (finer)\n"
    "uniform sampler2D u_base;    // Next coarser level (accumulated bloom)\n"
    "\n"
    SPT3D_POSTFX_UBO_BLOCK
    "\n"
    "out vec4 fragColor;\n"
    "\n"
    "// Kawase blur upsample: same kernel as downsample for consistent filtering.\n"
"vec4 KawaseUpsample(sampler2D tex, vec2 uv, vec2 texelSize, float radius) {\n"
"    vec4 sum = texture(tex, uv) * 4.0;\n"
"    sum += texture(tex, uv + vec2( texelSize.x,  texelSize.y) * radius);\n"
"    sum += texture(tex, uv + vec2(-texelSize.x,  texelSize.y) * radius);\n"
"    sum += texture(tex, uv + vec2( texelSize.x, -texelSize.y) * radius);\n"
"    sum += texture(tex, uv + vec2(-texelSize.x, -texelSize.y) * radius);\n"
"    return sum / 8.0;\n"
"}\n"
    "\n"
    "void main() {\n"
    "    vec2 texelSize = screenParams.zw;\n"
    "    float radius = bloomParams.z;\n"
    "\n"
    "    // Upsample current level with Kawase blur\n"
    "    vec4 blurred = KawaseUpsample(u_input, v_uv, texelSize, radius);\n"
    "\n"
    "    // Additive blend with coarser base (accumulated from larger scale)\n"
    "    vec4 baseColor = texture(u_base, v_uv);\n"
    "\n"
    "    // Average blend: prevents additive explosion over multiple upsample iterations.\n"
    "    // Pure additive causes exponential growth (3->6->9->12+) that saturates\n"
    "    // ACES tone mapping to white. Averaging keeps bloom values bounded.\n"
    "    fragColor = (blurred + baseColor) * 0.5;\n"
    "}\n";

const char* const PostFXShaderChunks::kBloomCompositeFS =
    "#version 300 es\n"
    "precision highp float;\n"
    "precision highp sampler2D;\n"
    "\n"
    "in vec2 v_uv;\n"
    "\n"
    "uniform sampler2D u_sceneColor;   // Original scene (HDR)\n"
    "uniform sampler2D u_bloom;        // Accumulated bloom result\n"
    "\n"
    SPT3D_POSTFX_UBO_BLOCK
    "\n"
    "out vec4 fragColor;\n"
    "\n"
    "void main() {\n"
    "    vec3 scene = texture(u_sceneColor, v_uv).rgb;\n"
    "    vec3 bloom = texture(u_bloom, v_uv).rgb;\n"
    "\n"
    "    // Add bloom to scene with intensity control\n"
    "    fragColor = vec4(scene + bloom * bloomParams.y, 1.0);\n"
    "}\n";

// =========================================================================
//  kFXAAFS — FXAA 3.11 Quality 12 (WebGL2 / GLES 3.0 compatible)
//
//  Reference: Timothy Lottes' FXAA 3.11 whitepaper
//  Simplified for single-pass fullscreen post-processing.
//
//  Uniforms:
//    u_sceneColor  — input scene texture (unit 0)
//    PostFXData UBO — screenParams.zw = texelSize, fxaaParams.xyz
// =========================================================================
const char* const PostFXShaderChunks::kFXAAFS =
    "#version 300 es\n"
    "precision highp float;\n"
    "precision highp sampler2D;\n"
    "\n"
    "in vec2 v_uv;\n"
    "\n"
    "uniform sampler2D u_sceneColor;\n"
    "\n"
    SPT3D_POSTFX_UBO_BLOCK
    "\n"
    "out vec4 fragColor;\n"
    "\n"
    "// ===================================================================\n"
    "// Classic Lottes FXAA — 9 texture fetches, correct luma-bounded blend\n"
    "// Reference: Timothy Lottes' original FXAA whitepaper (pre-3.11)\n"
    "//\n"
    "// Algorithm:\n"
    "//   1. Sample diagonal neighbors, compute luma gradient → edge direction\n"
    "//   2. dir is scaled to UV space (pixels * rcpFrame)\n"
    "//   3. rgbA = 2 inner samples at ±1/6 of span (tighter blend)\n"
    "//   4. rgbB = rgbA*0.5 + 2 outer samples at ±1/2 of span (wider blend)\n"
    "//   5. If rgbB luma falls outside [lumaMin,lumaMax] → use rgbA (safe)\n"
    "//      else use rgbB (smoother across longer edges)\n"
    "// ===================================================================\n"
    "\n"
    "void main() {\n"
    "    vec2 rcpFrame = screenParams.zw;\n"
    "    float spanMax   = fxaaParams.x;\n"
    "    float reduceMin = fxaaParams.y;\n"
    "    float reduceMul = fxaaParams.z;\n"
    "\n"
    "    // 1. Sample center + 4 diagonal neighbors (5 fetches)\n"
    "    vec3 luma = vec3(0.299, 0.587, 0.114);\n"
    "    vec3 rgbNW = texture(u_sceneColor, v_uv + vec2(-1.0, -1.0) * rcpFrame).rgb;\n"
    "    vec3 rgbNE = texture(u_sceneColor, v_uv + vec2( 1.0, -1.0) * rcpFrame).rgb;\n"
    "    vec3 rgbSW = texture(u_sceneColor, v_uv + vec2(-1.0,  1.0) * rcpFrame).rgb;\n"
    "    vec3 rgbSE = texture(u_sceneColor, v_uv + vec2( 1.0,  1.0) * rcpFrame).rgb;\n"
    "    vec3 rgbM  = texture(u_sceneColor, v_uv).rgb;\n"
    "\n"
    "    float lumaNW = dot(rgbNW, luma);\n"
    "    float lumaNE = dot(rgbNE, luma);\n"
    "    float lumaSW = dot(rgbSW, luma);\n"
    "    float lumaSE = dot(rgbSE, luma);\n"
    "    float lumaM  = dot(rgbM,  luma);\n"
    "\n"
    "    float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));\n"
    "    float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));\n"
    "\n"
    "    // 2. Compute edge direction (UV-space after * rcpFrame)\n"
    "    vec2 dir;\n"
    "    dir.x = -((lumaNW + lumaNE) - (lumaSW + lumaSE));\n"
    "    dir.y =  ((lumaNW + lumaSW) - (lumaNE + lumaSE));\n"
    "\n"
    "    float dirReduce = max(\n"
    "        (lumaNW + lumaNE + lumaSW + lumaSE) * (0.25 * reduceMin),\n"
    "        reduceMin);\n"
    "    float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);\n"
    "\n"
    "    // Clamp to spanMax pixels, then convert to UV space\n"
    "    dir = clamp(dir * rcpDirMin, vec2(-spanMax), vec2(spanMax)) * rcpFrame;\n"
    "\n"
    "    // 3. Inner blend (2 fetches): samples at -1/6 and +1/6 of span\n"
    "    vec3 rgbA = 0.5 * (\n"
    "        texture(u_sceneColor, v_uv + dir * (1.0/3.0 - 0.5)).rgb +\n"
    "        texture(u_sceneColor, v_uv + dir * (2.0/3.0 - 0.5)).rgb);\n"
    "\n"
    "    // 4. Outer blend (2 more fetches): samples at -1/2 and +1/2 of span\n"
    "    vec3 rgbB = rgbA * 0.5 + 0.25 * (\n"
    "        texture(u_sceneColor, v_uv + dir * (0.0/3.0 - 0.5)).rgb +\n"
    "        texture(u_sceneColor, v_uv + dir * (3.0/3.0 - 0.5)).rgb);\n"
    "\n"
    "    // 5. Safety check: if wider blend leaks outside luma range, use inner\n"
    "    float lumaB = dot(rgbB, luma);\n"
    "    vec3 color = ((lumaB < lumaMin) || (lumaB > lumaMax)) ? rgbA : rgbB;\n"
    "\n"
    "    fragColor = vec4(color, 1.0);\n"
    "}\n";

} // namespace spt3d
