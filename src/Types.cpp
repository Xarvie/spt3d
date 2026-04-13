#include "Types.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cmath>
#include <iostream>

namespace spt3d {
    static LogLvl g_logLevel = LogLvl::Info;
    static LogFn g_logCallback = nullptr;

    Vec4 ToVec4(Color c) { return Vec4(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f); }

    Vec3 ToVec3(Color c) { return Vec3(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f); }

    Color FromVec4(Vec4 v) {
        return Color{
            static_cast<uint8_t>(v.x * 255.0f),
            static_cast<uint8_t>(v.y * 255.0f),
            static_cast<uint8_t>(v.z * 255.0f),
            static_cast<uint8_t>(v.w * 255.0f)
        };
    }

    Color FromVec3(Vec3 v) {
        return Color{
            static_cast<uint8_t>(v.x * 255.0f),
            static_cast<uint8_t>(v.y * 255.0f),
            static_cast<uint8_t>(v.z * 255.0f),
            255
        };
    }

    Vec3 ToHSV(Color c) {
        Vec3 rgb = ToVec3(c);
        float maxVal = std::max({rgb.x, rgb.y, rgb.z});
        float minVal = std::min({rgb.x, rgb.y, rgb.z});
        float delta = maxVal - minVal;

        float h = 0.0f;
        float s = (maxVal > 0.0f) ? delta / maxVal : 0.0f;
        float v = maxVal;

        if (delta > 0.0f) {
            if (maxVal == rgb.x) {
                h = 60.0f * std::fmod((rgb.y - rgb.z) / delta, 6.0f);
            } else if (maxVal == rgb.y) {
                h = 60.0f * ((rgb.z - rgb.x) / delta + 2.0f);
            } else {
                h = 60.0f * ((rgb.x - rgb.y) / delta + 4.0f);
            }
        }
        if (h < 0.0f) h += 360.0f;

        return Vec3(h, s, v);
    }

    Color FromHSV(float h, float s, float v, float a) {
        float c = v * s;
        float x = c * (1.0f - std::abs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
        float m = v - c;

        Vec3 rgb;
        if (h < 60.0f) rgb = Vec3(c, x, 0.0f);
        else if (h < 120.0f) rgb = Vec3(x, c, 0.0f);
        else if (h < 180.0f) rgb = Vec3(0.0f, c, x);
        else if (h < 240.0f) rgb = Vec3(0.0f, x, c);
        else if (h < 300.0f) rgb = Vec3(x, 0.0f, c);
        else rgb = Vec3(c, 0.0f, x);

        return FromVec4(Vec4(rgb.x + m, rgb.y + m, rgb.z + m, a));
    }

    Color FromHex(uint32_t hex) {
        return Color{
            static_cast<uint8_t>((hex >> 24) & 0xFF),
            static_cast<uint8_t>((hex >> 16) & 0xFF),
            static_cast<uint8_t>((hex >> 8) & 0xFF),
            static_cast<uint8_t>(hex & 0xFF)
        };
    }

    Color CLerp(Color a, Color b, float t) {
        return FromVec4(glm::mix(ToVec4(a), ToVec4(b), t));
    }

    Color CAlpha(Color c, float alpha) {
        return Color{c.r, c.g, c.b, static_cast<uint8_t>(alpha * 255.0f)};
    }

    bool Contains(Rect r, Vec2 p) {
        return p.x >= r.x && p.x <= r.x + r.w && p.y >= r.y && p.y <= r.y + r.h;
    }

    bool Contains(AABB b, Vec3 p) {
        return p.x >= b.min.x && p.x <= b.max.x &&
               p.y >= b.min.y && p.y <= b.max.y &&
               p.z >= b.min.z && p.z <= b.max.z;
    }

    bool Overlaps(Rect a, Rect b) {
        return a.x < b.x + b.w && a.x + a.w > b.x &&
               a.y < b.y + b.h && a.y + a.h > b.y;
    }

    bool Overlaps(AABB a, AABB b) {
        return a.min.x <= b.max.x && a.max.x >= b.min.x &&
               a.min.y <= b.max.y && a.max.y >= b.min.y &&
               a.min.z <= b.max.z && a.max.z >= b.min.z;
    }

    Rect RectIntersect(Rect a, Rect b) {
        float x1 = std::max(a.x, b.x);
        float y1 = std::max(a.y, b.y);
        float x2 = std::min(a.x + a.w, b.x + b.w);
        float y2 = std::min(a.y + a.h, b.y + b.h);
        return {x1, y1, std::max(0.0f, x2 - x1), std::max(0.0f, y2 - y1)};
    }

    AABB AABBMerge(AABB a, AABB b) {
        return AABB{
            Vec3(std::min(a.min.x, b.min.x),
                 std::min(a.min.y, b.min.y),
                 std::min(a.min.z, b.min.z)),
            Vec3(std::max(a.max.x, b.max.x),
                 std::max(a.max.y, b.max.y),
                 std::max(a.max.z, b.max.z))
        };
    }

    AABB AABBTransform(AABB b, Mat4 m) {
        Vec3 corners[8] = {
            Vec3(b.min.x, b.min.y, b.min.z),
            Vec3(b.min.x, b.min.y, b.max.z),
            Vec3(b.min.x, b.max.y, b.min.z),
            Vec3(b.min.x, b.max.y, b.max.z),
            Vec3(b.max.x, b.min.y, b.min.z),
            Vec3(b.max.x, b.min.y, b.max.z),
            Vec3(b.max.x, b.max.y, b.min.z),
            Vec3(b.max.x, b.max.y, b.max.z)
        };

        AABB result;
        result.min = Vec3(std::numeric_limits<float>::max());
        result.max = Vec3(std::numeric_limits<float>::lowest());

        for (int i = 0; i < 8; ++i) {
            Vec3 transformed = M4Point(m, corners[i]);
            result.min = glm::min(result.min, transformed);
            result.max = glm::max(result.max, transformed);
        }
        return result;
    }

    RayHit RayVsAABB(Ray ray, AABB box) {
        RayHit hit;
        Vec3 invDir(1.0f / ray.dir.x, 1.0f / ray.dir.y, 1.0f / ray.dir.z);

        float t1 = (box.min.x - ray.origin.x) * invDir.x;
        float t2 = (box.max.x - ray.origin.x) * invDir.x;
        float t3 = (box.min.y - ray.origin.y) * invDir.y;
        float t4 = (box.max.y - ray.origin.y) * invDir.y;
        float t5 = (box.min.z - ray.origin.z) * invDir.z;
        float t6 = (box.max.z - ray.origin.z) * invDir.z;

        float tmin = std::max(std::max(std::min(t1, t2), std::min(t3, t4)), std::min(t5, t6));
        float tmax = std::min(std::min(std::max(t1, t2), std::max(t3, t4)), std::max(t5, t6));

        if (tmax < 0 || tmin > tmax) return hit;

        hit.hit = true;
        hit.dist = (tmin < 0) ? tmax : tmin;
        hit.point = ray.origin + ray.dir * hit.dist;
        return hit;
    }

    RayHit RayVsTriangle(Ray ray, Vec3 a, Vec3 b, Vec3 c) {
        RayHit hit;
        Vec3 edge1 = b - a;
        Vec3 edge2 = c - a;
        Vec3 h = glm::cross(ray.dir, edge2);
        float det = glm::dot(edge1, h);

        if (det > -0.00001f && det < 0.00001f) return hit;

        float invDet = 1.0f / det;
        Vec3 s = ray.origin - a;
        float u = invDet * glm::dot(s, h);

        if (u < 0.0f || u > 1.0f) return hit;

        Vec3 q = glm::cross(s, edge1);
        float v = invDet * glm::dot(ray.dir, q);

        if (v < 0.0f || u + v > 1.0f) return hit;

        float t = invDet * glm::dot(edge2, q);
        if (t > 0.00001f) {
            hit.hit = true;
            hit.dist = t;
            hit.point = ray.origin + ray.dir * t;
            hit.normal = glm::normalize(glm::cross(edge1, edge2));
        }
        return hit;
    }

    RayHit RayVsSphere(Ray ray, Sphere s) {
        RayHit hit;
        Vec3 oc = ray.origin - s.center;
        float a = glm::dot(ray.dir, ray.dir);
        float b = 2.0f * glm::dot(oc, ray.dir);
        float c = glm::dot(oc, oc) - s.radius * s.radius;
        float discriminant = b * b - 4 * a * c;

        if (discriminant < 0) return hit;

        float t = (-b - std::sqrt(discriminant)) / (2.0f * a);
        if (t > 0) {
            hit.hit = true;
            hit.dist = t;
            hit.point = ray.origin + ray.dir * t;
            hit.normal = glm::normalize(hit.point - s.center);
        }
        return hit;
    }

    RayHit RayVsPlane(Ray ray, Plane p) {
        RayHit hit;
        float denom = glm::dot(p.normal, ray.dir);
        if (std::abs(denom) < 0.00001f) return hit;

        float t = -(glm::dot(p.normal, ray.origin) + p.d) / denom;
        if (t > 0) {
            hit.hit = true;
            hit.dist = t;
            hit.point = ray.origin + ray.dir * t;
            hit.normal = p.normal;
        }
        return hit;
    }

    bool HitRects(Rect a, Rect b) {
        return Overlaps(a, b);
    }

    bool HitCircles(Vec2 c1, float r1, Vec2 c2, float r2) {
        float dx = c2.x - c1.x;
        float dy = c2.y - c1.y;
        float distSq = dx * dx + dy * dy;
        float radiusSum = r1 + r2;
        return distSq <= radiusSum * radiusSum;
    }

    bool HitCircleRect(Vec2 c, float r, Rect rect) {
        float closestX = std::clamp(c.x, rect.x, rect.x + rect.w);
        float closestY = std::clamp(c.y, rect.y, rect.y + rect.h);
        float dx = c.x - closestX;
        float dy = c.y - closestY;
        return (dx * dx + dy * dy) <= (r * r);
    }

    bool HitPointRect(Vec2 p, Rect r) {
        return Contains(r, p);
    }

    bool HitPointCircle(Vec2 p, Vec2 c, float r) {
        float dx = p.x - c.x;
        float dy = p.y - c.y;
        return (dx * dx + dy * dy) <= (r * r);
    }

    bool HitPointTriangle(Vec2 p, Vec2 a, Vec2 b, Vec2 c) {
        auto sign = [](Vec2 p1, Vec2 p2, Vec2 p3) {
            return (p1.x - p3.x) * (p2.y - p3.y) - (p2.x - p3.x) * (p1.y - p3.y);
        };

        float d1 = sign(p, a, b);
        float d2 = sign(p, b, c);
        float d3 = sign(p, c, a);

        bool hasNeg = (d1 < 0) || (d2 < 0) || (d3 < 0);
        bool hasPos = (d1 > 0) || (d2 > 0) || (d3 > 0);

        return !(hasNeg && hasPos);
    }

    bool HitLines(Vec2 a1, Vec2 a2, Vec2 b1, Vec2 b2, Vec2* out) {
        float denom = (a2.x - a1.x) * (b2.y - b1.y) - (a2.y - a1.y) * (b2.x - b1.x);
        if (std::abs(denom) < 0.00001f) return false;

        float t = ((b1.x - a1.x) * (b2.y - b1.y) - (b1.y - a1.y) * (b2.x - b1.x)) / denom;
        float u = ((b1.x - a1.x) * (a2.y - a1.y) - (b1.y - a1.y) * (a2.x - a1.x)) / denom;

        if (t >= 0 && t <= 1 && u >= 0 && u <= 1) {
            if (out) {
                out->x = a1.x + t * (a2.x - a1.x);
                out->y = a1.y + t * (a2.y - a1.y);
            }
            return true;
        }
        return false;
    }

    Mat4 ToMat4(Transform t) {
        return M4TRS(t.pos, t.rot, t.scl);
    }

    Transform FromMat4(Mat4 m) {
        Transform t;
        t.pos = Vec3(m[3]);
        t.scl = Vec3(glm::length(Vec3(m[0])), glm::length(Vec3(m[1])), glm::length(Vec3(m[2])));

        Mat3 rotMat(
            Vec3(m[0]) / t.scl.x,
            Vec3(m[1]) / t.scl.y,
            Vec3(m[2]) / t.scl.z
        );
        t.rot = glm::quat_cast(rotMat);
        return t;
    }

    Transform TLerp(Transform a, Transform b, float t) {
        Transform result;
        result.pos = glm::mix(a.pos, b.pos, t);
        result.rot = glm::slerp(a.rot, b.rot, t);
        result.scl = glm::mix(a.scl, b.scl, t);
        return result;
    }

    Mat4 ViewMat(const Camera3D &c) { return glm::lookAt(c.position, c.target, c.up); }

    Mat4 ProjMat(const Camera3D &c, float aspect) {
        if (c.ortho) {
            float halfH = c.orthoSize;
            float halfW = c.orthoSize * aspect;
            return glm::ortho(-halfW, halfW, -halfH, halfH, c.near_clip, c.far_clip);
        } else {
            return glm::perspective(glm::radians(c.fov), aspect, c.near_clip, c.far_clip);
        }
    }

    Mat4 ViewProjMat(const Camera3D &c, float aspect) { return ProjMat(c, aspect) * ViewMat(c); }

    Mat4 CamMat2D(const Camera2D &c) {
        Mat4 mat(1.0f);
        mat = glm::translate(mat, Vec3(c.offset.x, c.offset.y, 0.0f));
        mat = glm::rotate(mat, c.rotation, Vec3(0.0f, 0.0f, 1.0f));
        mat = glm::scale(mat, Vec3(c.zoom, c.zoom, 1.0f));
        mat = glm::translate(mat, Vec3(-c.target.x, -c.target.y, 0.0f));
        return mat;
    }

    Ray ScreenRay(const Camera3D &c, Vec2 screen, int sw, int sh) {
        float x = (2.0f * screen.x) / sw - 1.0f;
        float y = 1.0f - (2.0f * screen.y) / sh;

        Mat4 proj = ProjMat(c, static_cast<float>(sw) / sh);
        Mat4 view = ViewMat(c);
        Mat4 invProj = glm::inverse(proj);
        Mat4 invView = glm::inverse(view);

        Vec4 rayClip(x, y, -1.0f, 1.0f);
        Vec4 rayEye = invProj * rayClip;
        rayEye = Vec4(rayEye.x, rayEye.y, -1.0f, 0.0f);
        Vec4 rayWorld = invView * rayEye;

        Ray ray;
        ray.origin = c.position;
        ray.dir = glm::normalize(Vec3(rayWorld));
        return ray;
    }

    Vec2 WorldToScreen3D(const Camera3D &c, Vec3 pos, int sw, int sh) {
        Mat4 vp = ViewProjMat(c, static_cast<float>(sw) / sh);
        Vec4 clip = vp * Vec4(pos, 1.0f);
        Vec3 ndc = Vec3(clip) / clip.w;
        return Vec2((ndc.x + 1.0f) * 0.5f * sw, (1.0f - ndc.y) * 0.5f * sh);
    }

    Vec3 ScreenToWorld3D(const Camera3D &c, Vec2 screen, float depth, int sw, int sh) {
        float x = (2.0f * screen.x) / sw - 1.0f;
        float y = 1.0f - (2.0f * screen.y) / sh;

        Mat4 invProj = glm::inverse(ProjMat(c, static_cast<float>(sw) / sh));
        Mat4 invView = glm::inverse(ViewMat(c));

        Vec4 rayEye = invProj * Vec4(x, y, depth * 2.0f - 1.0f, 1.0f);
        Vec4 rayWorld = invView * Vec4(rayEye.x, rayEye.y, rayEye.z, 0.0f);
        return Vec3(rayWorld);
    }

    Vec2 ScreenToWorld2D(const Camera2D &c, Vec2 screen) {
        Mat4 inv = glm::inverse(CamMat2D(c));
        Vec4 world = inv * Vec4(screen.x, screen.y, 0.0f, 1.0f);
        return Vec2(world.x, world.y);
    }

    Vec2 WorldToScreen2D(const Camera2D &c, Vec2 world) {
        Mat4 mat = CamMat2D(c);
        Vec4 screen = mat * Vec4(world.x, world.y, 0.0f, 1.0f);
        return Vec2(screen.x, screen.y);
    }

    void SetLogLevel(LogLvl lvl) {
        g_logLevel = lvl;
    }

    void Log(LogLvl lvl, const char *fmt, ...) {
        if (static_cast<uint8_t>(lvl) < static_cast<uint8_t>(g_logLevel)) return;

        char buffer[4096];
        va_list args;
        va_start(args, fmt);
        vsnprintf(buffer, sizeof(buffer), fmt, args);
        va_end(args);

        if (g_logCallback) {
            g_logCallback(lvl, buffer);
        } else {
            const char* prefix = "";
            switch (lvl) {
                case LogLvl::Trace: prefix = "[TRACE] "; break;
                case LogLvl::Debug: prefix = "[DEBUG] "; break;
                case LogLvl::Info:  prefix = "[INFO]  "; break;
                case LogLvl::Warn:  prefix = "[WARN]  "; break;
                case LogLvl::Error: prefix = "[ERROR] "; break;
                case LogLvl::Fatal: prefix = "[FATAL] "; break;
                default: break;
            }
            // [fix] Use std::cout instead of printf for better WASM compatibility
            std::cout << prefix << buffer << std::endl;
        }
    }

    void SetLogCallback(LogFn fn) {
        g_logCallback = fn;
    }

    float Randf() {
        return static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX);
    }

    float RandRange(float min, float max) {
        return min + Randf() * (max - min);
    }

    int Randi(int min, int max) {
        return min + std::rand() % (max - min + 1);
    }

    Vec2 RandInCircle(float radius) {
        float angle = Randf() * 6.28318530718f;
        float r = radius * std::sqrt(Randf());
        return Vec2(std::cos(angle) * r, std::sin(angle) * r);
    }

    Vec3 RandInSphere(float radius) {
        float theta = Randf() * 6.28318530718f;
        float phi = std::acos(2.0f * Randf() - 1.0f);
        float r = radius * std::cbrt(Randf());
        return Vec3(
            r * std::sin(phi) * std::cos(theta),
            r * std::sin(phi) * std::sin(theta),
            r * std::cos(phi)
        );
    }

    Vec3 RandOnSphere(float radius) {
        float theta = Randf() * 6.28318530718f;
        float phi = std::acos(2.0f * Randf() - 1.0f);
        return Vec3(
            radius * std::sin(phi) * std::cos(theta),
            radius * std::sin(phi) * std::sin(theta),
            radius * std::cos(phi)
        );
    }

    void SeedRand(uint64_t seed) {
        std::srand(static_cast<unsigned int>(seed));
    }
}
