#pragma once

#include <algorithm>
#include <cmath>

#include "../Camera/Camera.h"

namespace nova {
namespace physics {

enum class ColliderType : int {
    Box = 0,
    Sphere = 1,
    Capsule = 2,
    TriangleMesh = 3
};

struct Sphere {
    Vec3 center;
    float radius = 0.5f;
};

struct Capsule {
    Vec3 a;
    Vec3 b;
    float radius = 0.5f;
};

struct Aabb {
    Vec3 minimum;
    Vec3 maximum;
};

struct Triangle {
    Vec3 a;
    Vec3 b;
    Vec3 c;
};

struct Contact {
    Vec3 normal;       // Points out of shape B and into shape A.
    Vec3 point;
    float penetration = 0.0f;
    bool hit = false;
};

inline Vec3 closestPointOnSegment(const Vec3& point, const Vec3& a,
                                  const Vec3& b) {
    const Vec3 ab = b - a;
    const float denominator = dot(ab, ab);
    const float t = denominator > 1.0e-10f
            ? std::clamp(dot(point - a, ab) / denominator, 0.0f, 1.0f)
            : 0.0f;
    return a + ab * t;
}

inline Vec3 closestPointOnTriangle(const Vec3& p, const Triangle& triangle) {
    const Vec3 ab = triangle.b - triangle.a;
    const Vec3 ac = triangle.c - triangle.a;
    const Vec3 ap = p - triangle.a;
    const float d1 = dot(ab, ap);
    const float d2 = dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f) return triangle.a;

    const Vec3 bp = p - triangle.b;
    const float d3 = dot(ab, bp);
    const float d4 = dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) return triangle.b;

    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        const float v = d1 / std::max(d1 - d3, 1.0e-10f);
        return triangle.a + ab * v;
    }

    const Vec3 cp = p - triangle.c;
    const float d5 = dot(ab, cp);
    const float d6 = dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) return triangle.c;

    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        const float w = d2 / std::max(d2 - d6, 1.0e-10f);
        return triangle.a + ac * w;
    }

    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        const float w = (d4 - d3) /
                std::max((d4 - d3) + (d5 - d6), 1.0e-10f);
        return triangle.b + (triangle.c - triangle.b) * w;
    }

    const float denominator = std::max(va + vb + vc, 1.0e-10f);
    const float inverse = 1.0f / denominator;
    const float v = vb * inverse;
    const float w = vc * inverse;
    return triangle.a + ab * v + ac * w;
}

inline Contact sphereSphere(const Sphere& a, const Sphere& b) {
    const Vec3 delta = a.center - b.center;
    const float distanceSquared = dot(delta, delta);
    const float radius = std::max(0.0f, a.radius) + std::max(0.0f, b.radius);
    if (distanceSquared >= radius * radius) return {};
    const float distance = std::sqrt(std::max(distanceSquared, 1.0e-12f));
    const Vec3 normal = distance > 1.0e-6f
            ? delta / distance : Vec3(0.0f, 1.0f, 0.0f);
    return {normal, b.center + normal * b.radius, radius - distance, true};
}

inline Contact sphereAabb(const Sphere& sphere, const Aabb& box) {
    const Vec3 closest(
        std::clamp(sphere.center.x, box.minimum.x, box.maximum.x),
        std::clamp(sphere.center.y, box.minimum.y, box.maximum.y),
        std::clamp(sphere.center.z, box.minimum.z, box.maximum.z));
    Vec3 delta = sphere.center - closest;
    const float distanceSquared = dot(delta, delta);
    const float radius = std::max(0.0f, sphere.radius);
    if (distanceSquared > 1.0e-12f) {
        const float distance = std::sqrt(distanceSquared);
        if (distance >= radius) return {};
        return {delta / distance, closest, radius - distance, true};
    }

    const float dx = std::min(sphere.center.x - box.minimum.x,
                              box.maximum.x - sphere.center.x);
    const float dy = std::min(sphere.center.y - box.minimum.y,
                              box.maximum.y - sphere.center.y);
    const float dz = std::min(sphere.center.z - box.minimum.z,
                              box.maximum.z - sphere.center.z);
    if (dx <= dy && dx <= dz) {
        const bool nearerMinimum = sphere.center.x - box.minimum.x <
                                   box.maximum.x - sphere.center.x;
        return {Vec3(nearerMinimum ? -1.0f : 1.0f, 0, 0), sphere.center,
                radius + dx, true};
    }
    if (dy <= dz) {
        const bool nearerMinimum = sphere.center.y - box.minimum.y <
                                   box.maximum.y - sphere.center.y;
        return {Vec3(0, nearerMinimum ? -1.0f : 1.0f, 0), sphere.center,
                radius + dy, true};
    }
    const bool nearerMinimum = sphere.center.z - box.minimum.z <
                               box.maximum.z - sphere.center.z;
    return {Vec3(0, 0, nearerMinimum ? -1.0f : 1.0f), sphere.center,
            radius + dz, true};
}

inline Contact capsuleAabb(const Capsule& capsule, const Aabb& box) {
    // Minimize point-to-AABB distance along the capsule axis using a bounded
    // ternary search. The one-dimensional objective is convex.
    float lo = 0.0f, hi = 1.0f;
    for (int iteration = 0; iteration < 28; ++iteration) {
        const float t1 = lo + (hi - lo) / 3.0f;
        const float t2 = hi - (hi - lo) / 3.0f;
        const Vec3 p1 = capsule.a + (capsule.b - capsule.a) * t1;
        const Vec3 p2 = capsule.a + (capsule.b - capsule.a) * t2;
        auto distanceToBox = [&](const Vec3& p) {
            const Vec3 q(std::clamp(p.x, box.minimum.x, box.maximum.x),
                         std::clamp(p.y, box.minimum.y, box.maximum.y),
                         std::clamp(p.z, box.minimum.z, box.maximum.z));
            const Vec3 d = p - q;
            return dot(d, d);
        };
        if (distanceToBox(p1) <= distanceToBox(p2)) hi = t2;
        else lo = t1;
    }
    const Vec3 axisPoint = capsule.a + (capsule.b - capsule.a) * ((lo + hi) * 0.5f);
    const Sphere sphere{axisPoint, capsule.radius};
    return sphereAabb(sphere, box);
}

inline Contact sphereTriangle(const Sphere& sphere, const Triangle& triangle) {
    const Vec3 closest = closestPointOnTriangle(sphere.center, triangle);
    Vec3 delta = sphere.center - closest;
    const float distanceSquared = dot(delta, delta);
    const float radius = std::max(0.0f, sphere.radius);
    if (distanceSquared >= radius * radius) return {};
    const float distance = std::sqrt(std::max(distanceSquared, 1.0e-12f));
    Vec3 normal;
    if (distance > 1.0e-6f) {
        normal = delta / distance;
    } else {
        normal = normalize(cross(triangle.b - triangle.a,
                                 triangle.c - triangle.a));
        if (length(normal) < 1.0e-6f) return {};
    }
    return {normal, closest, radius - distance, true};
}

inline Contact capsuleTriangle(const Capsule& capsule, const Triangle& triangle) {
    // Conservative segment sampling catches contacts along the capsule shaft.
    Contact best;
    constexpr int samples = 8;
    for (int i = 0; i <= samples; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(samples);
        const Vec3 center = capsule.a + (capsule.b - capsule.a) * t;
        const Contact candidate = sphereTriangle(Sphere{center, capsule.radius}, triangle);
        if (candidate.hit && candidate.penetration > best.penetration)
            best = candidate;
    }
    return best;
}

inline bool validRadius(float radius) {
    return std::isfinite(radius) && radius > 0.0f && radius <= 10000.0f;
}

} // namespace physics
} // namespace nova
