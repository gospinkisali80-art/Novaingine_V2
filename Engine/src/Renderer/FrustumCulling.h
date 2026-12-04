#pragma once

#include <algorithm>
#include <array>
#include <limits>
#include <cmath>

#include "../Camera/Camera.h"
#include "../Scene/Scene.h"

namespace nova {
namespace rendering {

struct Bounds3 {
    Vec3 minimum;
    Vec3 maximum;
};

struct Plane {
    Vec3 normal;
    float distance = 0.0f;
};

struct Frustum {
    std::array<Plane, 6> planes{};
    bool valid = false;

    static Frustum fromViewProjection(const Mat4& matrix) {
        Frustum result;
        const float rows[4][4] = {
            {matrix.m[0], matrix.m[4], matrix.m[8], matrix.m[12]},
            {matrix.m[1], matrix.m[5], matrix.m[9], matrix.m[13]},
            {matrix.m[2], matrix.m[6], matrix.m[10], matrix.m[14]},
            {matrix.m[3], matrix.m[7], matrix.m[11], matrix.m[15]}
        };
        const int signs[6] = {1, -1, 1, -1, 1, -1};
        const int axes[6] = {0, 0, 1, 1, 2, 2};
        for (size_t i = 0; i < result.planes.size(); ++i) {
            const int axis = axes[i];
            const float sign = static_cast<float>(signs[i]);
            Plane& plane = result.planes[i];
            plane.normal = Vec3(rows[3][0] + sign * rows[axis][0],
                                rows[3][1] + sign * rows[axis][1],
                                rows[3][2] + sign * rows[axis][2]);
            plane.distance = rows[3][3] + sign * rows[axis][3];
            const float magnitude = length(plane.normal);
            if (magnitude < 1.0e-8f || !std::isfinite(magnitude)) return result;
            plane.normal = plane.normal / magnitude;
            plane.distance /= magnitude;
        }
        result.valid = true;
        return result;
    }

    bool intersects(const Bounds3& bounds) const {
        if (!valid) return true;
        for (const Plane& plane : planes) {
            const Vec3 positive(
                plane.normal.x >= 0.0f ? bounds.maximum.x : bounds.minimum.x,
                plane.normal.y >= 0.0f ? bounds.maximum.y : bounds.minimum.y,
                plane.normal.z >= 0.0f ? bounds.maximum.z : bounds.minimum.z);
            if (dot(plane.normal, positive) + plane.distance < 0.0f)
                return false;
        }
        return true;
    }
};

inline Vec3 rotateBoundsPoint(const Vec3& point, const Vec3& degrees) {
    constexpr float k = 0.017453292519943295f;
    const float x = degrees.x * k, y = degrees.y * k, z = degrees.z * k;
    const float cx = std::cos(x), sx = std::sin(x);
    const float cy = std::cos(y), sy = std::sin(y);
    const float cz = std::cos(z), sz = std::sin(z);
    const Vec3 rx(point.x, point.y * cx - point.z * sx,
                  point.y * sx + point.z * cx);
    const Vec3 ry(rx.x * cy + rx.z * sy, rx.y,
                  -rx.x * sy + rx.z * cy);
    return Vec3(ry.x * cz - ry.y * sz,
                ry.x * sz + ry.y * cz, ry.z);
}

inline Bounds3 transformBounds(const Bounds3& local, const Transform& transform) {
    Bounds3 result{
        Vec3(std::numeric_limits<float>::max(),
             std::numeric_limits<float>::max(),
             std::numeric_limits<float>::max()),
        Vec3(std::numeric_limits<float>::lowest(),
             std::numeric_limits<float>::lowest(),
             std::numeric_limits<float>::lowest())};
    for (int x = 0; x < 2; ++x) {
        for (int y = 0; y < 2; ++y) {
            for (int z = 0; z < 2; ++z) {
                Vec3 point(x ? local.maximum.x : local.minimum.x,
                           y ? local.maximum.y : local.minimum.y,
                           z ? local.maximum.z : local.minimum.z);
                point = Vec3(point.x * transform.scale.x,
                             point.y * transform.scale.y,
                             point.z * transform.scale.z);
                point = rotateBoundsPoint(point, transform.rotation) + transform.position;
                result.minimum.x = std::min(result.minimum.x, point.x);
                result.minimum.y = std::min(result.minimum.y, point.y);
                result.minimum.z = std::min(result.minimum.z, point.z);
                result.maximum.x = std::max(result.maximum.x, point.x);
                result.maximum.y = std::max(result.maximum.y, point.y);
                result.maximum.z = std::max(result.maximum.z, point.z);
            }
        }
    }
    return result;
}

} // namespace rendering
} // namespace nova
