#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>

#include "../Scene/Scene.h"
#include "../Geometry/Mesh.h"

namespace nova {

class PhysicsWorld {
public:
    static constexpr float PLAYER_RADIUS = 0.32f;
    static constexpr float PLAYER_HEIGHT = 1.72f;
    static constexpr float GRAVITY = 20.0f;
    static constexpr float JUMP_SPEED = 7.2f;

    using MeshMap = std::unordered_map<uint32_t, Mesh>;

    struct Aabb {
        Vec3 min;
        Vec3 max;
        bool valid = false;
    };

    static Vec3 rotatePoint(const Vec3& point, const Vec3& degrees) {
        constexpr float DEG_TO_RAD = 0.017453292519943295f;
        const float x = degrees.x * DEG_TO_RAD;
        const float y = degrees.y * DEG_TO_RAD;
        const float z = degrees.z * DEG_TO_RAD;
        const float cx = std::cos(x), sx = std::sin(x);
        const float cy = std::cos(y), sy = std::sin(y);
        const float cz = std::cos(z), sz = std::sin(z);
        Vec3 p(point.x, point.y * cx - point.z * sx, point.y * sx + point.z * cx);
        p = Vec3(p.x * cy + p.z * sy, p.y, -p.x * sy + p.z * cy);
        return Vec3(p.x * cz - p.y * sz, p.x * sz + p.y * cz, p.z);
    }

    static Vec3 transformPoint(const SceneObject& object, const Vec3& point) {
        Vec3 scaled(point.x * object.transform.scale.x,
                    point.y * object.transform.scale.y,
                    point.z * object.transform.scale.z);
        return rotatePoint(scaled, object.transform.rotation) + object.transform.position;
    }

    static Aabb boundsFor(const SceneObject& object) {
        Aabb result;
        const Vec3 half(std::fabs(object.transform.scale.x) * 0.5f,
                        std::fabs(object.transform.scale.y) * 0.5f,
                        std::fabs(object.transform.scale.z) * 0.5f);
        if (object.primitive == PrimitiveType::Plane) {
            result.min = Vec3(object.transform.position.x - half.x,
                              object.transform.position.y - 0.025f,
                              object.transform.position.z - half.z);
            result.max = Vec3(object.transform.position.x + half.x,
                              object.transform.position.y + 0.025f,
                              object.transform.position.z + half.z);
            result.valid = true;
            return result;
        }
        const float maxFloat = 3.402823466e+38F;
        result.min = Vec3(maxFloat, maxFloat, maxFloat);
        result.max = Vec3(-maxFloat, -maxFloat, -maxFloat);
        for (int ix = -1; ix <= 1; ix += 2) {
            for (int iy = -1; iy <= 1; iy += 2) {
                for (int iz = -1; iz <= 1; iz += 2) {
                    Vec3 corner(half.x * static_cast<float>(ix),
                                half.y * static_cast<float>(iy),
                                half.z * static_cast<float>(iz));
                    corner = rotatePoint(corner, object.transform.rotation) + object.transform.position;
                    result.min.x = std::min(result.min.x, corner.x);
                    result.min.y = std::min(result.min.y, corner.y);
                    result.min.z = std::min(result.min.z, corner.z);
                    result.max.x = std::max(result.max.x, corner.x);
                    result.max.y = std::max(result.max.y, corner.y);
                    result.max.z = std::max(result.max.z, corner.z);
                }
            }
        }
        result.valid = true;
        return result;
    }

    static Aabb boundsFor(const SceneObject& object, const MeshMap& customMeshes) {
        auto found = customMeshes.find(object.id);
        if (found == customMeshes.end() || !found->second.getBounds().valid)
            return boundsFor(object);

        const Bounds& local = found->second.getBounds();
        const float maxFloat = 3.402823466e+38F;
        Aabb result;
        result.min = Vec3(maxFloat, maxFloat, maxFloat);
        result.max = Vec3(-maxFloat, -maxFloat, -maxFloat);
        for (int ix = 0; ix <= 1; ++ix) {
            for (int iy = 0; iy <= 1; ++iy) {
                for (int iz = 0; iz <= 1; ++iz) {
                    Vec3 corner(ix ? local.maximum.x : local.minimum.x,
                                iy ? local.maximum.y : local.minimum.y,
                                iz ? local.maximum.z : local.minimum.z);
                    corner = transformPoint(object, corner);
                    result.min.x = std::min(result.min.x, corner.x);
                    result.min.y = std::min(result.min.y, corner.y);
                    result.min.z = std::min(result.min.z, corner.z);
                    result.max.x = std::max(result.max.x, corner.x);
                    result.max.y = std::max(result.max.y, corner.y);
                    result.max.z = std::max(result.max.z, corner.z);
                }
            }
        }
        result.valid = true;
        return result;
    }

    static bool overlapsHorizontal(float x, float z, const Aabb& box) {
        return x + PLAYER_RADIUS > box.min.x && x - PLAYER_RADIUS < box.max.x &&
               z + PLAYER_RADIUS > box.min.z && z - PLAYER_RADIUS < box.max.z;
    }

    static bool overlapsBody(float x, float foot, float z, const Aabb& box) {
        return overlapsHorizontal(x, z, box) &&
               foot + PLAYER_HEIGHT > box.min.y + 0.001f &&
               foot < box.max.y - 0.001f;
    }

    static float pointSegmentDistanceSquaredXZ(float x, float z, const Vec3& a, const Vec3& b) {
        const float dx = b.x - a.x, dz = b.z - a.z;
        const float lengthSquared = dx * dx + dz * dz;
        const float t = lengthSquared < 1.0e-10f ? 0.0f :
                std::clamp(((x - a.x) * dx + (z - a.z) * dz) / lengthSquared, 0.0f, 1.0f);
        const float px = a.x + dx * t, pz = a.z + dz * t;
        const float ex = x - px, ez = z - pz;
        return ex * ex + ez * ez;
    }

    static bool pointInsideTriangleXZ(float x, float z,
                                      const Vec3& a, const Vec3& b, const Vec3& c) {
        const float denominator = (b.z - c.z) * (a.x - c.x) +
                                  (c.x - b.x) * (a.z - c.z);
        if (std::fabs(denominator) < 1.0e-8f) return false;
        const float u = ((b.z - c.z) * (x - c.x) +
                         (c.x - b.x) * (z - c.z)) / denominator;
        const float v = ((c.z - a.z) * (x - c.x) +
                         (a.x - c.x) * (z - c.z)) / denominator;
        const float w = 1.0f - u - v;
        constexpr float epsilon = -1.0e-4f;
        return u >= epsilon && v >= epsilon && w >= epsilon;
    }

    static bool meshTriangleWallCollision(const SceneObject& object, const Mesh& mesh,
                                          float x, float foot, float z) {
        const auto& vertices = mesh.getVertices();
        const auto& indices = mesh.getIndices();
        const float radiusSquared = PLAYER_RADIUS * PLAYER_RADIUS;
        for (size_t i = 0; i + 2 < indices.size(); i += 3) {
            const uint32_t ia = indices[i], ib = indices[i + 1], ic = indices[i + 2];
            if (ia >= vertices.size() || ib >= vertices.size() || ic >= vertices.size()) continue;
            const Vec3 a = transformPoint(object, vertices[ia].position);
            const Vec3 b = transformPoint(object, vertices[ib].position);
            const Vec3 c = transformPoint(object, vertices[ic].position);
            const float minY = std::min(a.y, std::min(b.y, c.y));
            const float maxY = std::max(a.y, std::max(b.y, c.y));
            if (maxY < foot + 0.01f || minY > foot + PLAYER_HEIGHT - 0.01f) continue;

            const Vec3 ab = b - a, ac = c - a;
            Vec3 normal(ab.y * ac.z - ab.z * ac.y,
                        ab.z * ac.x - ab.x * ac.z,
                        ab.x * ac.y - ab.y * ac.x);
            const float normalLength = std::sqrt(normal.x * normal.x +
                                                  normal.y * normal.y +
                                                  normal.z * normal.z);
            if (normalLength < 1.0e-8f) continue;
            normal = Vec3(normal.x / normalLength, normal.y / normalLength,
                          normal.z / normalLength);
            if (std::fabs(normal.y) > 0.78f) {
                // Floors are handled by the landing test below. A horizontal
                // mesh surface inside the player's body (for example a table
                // top or platform edge) must still block the player.
                if (pointInsideTriangleXZ(x, z, a, b, c)) {
                    const float denominator = (b.z - c.z) * (a.x - c.x) +
                                              (c.x - b.x) * (a.z - c.z);
                    if (std::fabs(denominator) > 1.0e-8f) {
                        const float u = ((b.z - c.z) * (x - c.x) +
                                         (c.x - b.x) * (z - c.z)) / denominator;
                        const float v = ((c.z - a.z) * (x - c.x) +
                                         (a.x - c.x) * (z - c.z)) / denominator;
                        const float w = 1.0f - u - v;
                        const float surfaceY = u * a.y + v * b.y + w * c.y;
                        if (surfaceY > foot + 0.01f &&
                            surfaceY < foot + PLAYER_HEIGHT - 0.01f) return true;
                    }
                }
                continue;
            }

            float distanceSquared = pointInsideTriangleXZ(x, z, a, b, c) ? 0.0f :
                    std::min(pointSegmentDistanceSquaredXZ(x, z, a, b),
                    std::min(pointSegmentDistanceSquaredXZ(x, z, b, c),
                             pointSegmentDistanceSquaredXZ(x, z, c, a)));
            if (distanceSquared < radiusSquared) return true;
        }
        return false;
    }

    static bool meshSurfaceHeightAtXZ(const SceneObject& object, const Mesh& mesh,
                                      float x, float z, float minHeight, float maxHeight,
                                      bool preferHighest, float& height) {
        const auto& vertices = mesh.getVertices();
        const auto& indices = mesh.getIndices();
        bool found = false;
        float best = preferHighest ? -3.402823466e+38F : 3.402823466e+38F;
        for (size_t i = 0; i + 2 < indices.size(); i += 3) {
            const uint32_t ia = indices[i], ib = indices[i + 1], ic = indices[i + 2];
            if (ia >= vertices.size() || ib >= vertices.size() || ic >= vertices.size()) continue;
            const Vec3 a = transformPoint(object, vertices[ia].position);
            const Vec3 b = transformPoint(object, vertices[ib].position);
            const Vec3 c = transformPoint(object, vertices[ic].position);
            if (!pointInsideTriangleXZ(x, z, a, b, c)) continue;

            const float denominator = (b.z - c.z) * (a.x - c.x) +
                                      (c.x - b.x) * (a.z - c.z);
            if (std::fabs(denominator) < 1.0e-8f) continue;
            const float u = ((b.z - c.z) * (x - c.x) +
                             (c.x - b.x) * (z - c.z)) / denominator;
            const float v = ((c.z - a.z) * (x - c.x) +
                             (a.x - c.x) * (z - c.z)) / denominator;
            const float w = 1.0f - u - v;
            const float y = u * a.y + v * b.y + w * c.y;

            // Only surfaces inside the foot/head sweep can cause a contact.
            // This avoids confusing a mesh's floor with its ceiling and works
            // with either clockwise or counter-clockwise triangle winding.
            if (y < minHeight - 0.02f || y > maxHeight + 0.02f) continue;
            if (!found || (preferHighest ? y > best : y < best)) {
                best = y;
                found = true;
            }
        }
        if (found) height = best;
        return found;
    }

    static bool hasWallCollision(const Scene& scene, const MeshMap& customMeshes,
                                 float x, float foot, float z) {
        for (const SceneObject& object : scene.getObjects()) {
            if (!object.visible || !object.isStatic) continue;
            auto mesh = customMeshes.find(object.id);
            const Aabb box = boundsFor(object, customMeshes);
            if (!box.valid || !overlapsBody(x, foot, z, box)) continue;
            if (mesh != customMeshes.end()) {
                if (meshTriangleWallCollision(object, mesh->second, x, foot, z)) return true;
            } else {
                if (object.primitive == PrimitiveType::Plane) continue;
                return true;
            }
        }
        return false;
    }

    static void step(const Scene& scene, const MeshMap& customMeshes,
                     Camera& camera, float forwardInput, float rightInput, float jumpInput,
                     float deltaTime, float movementSpeed, float& verticalVelocity,
                     bool& grounded, bool& jumpWasPressed) {
        const float dt = std::clamp(deltaTime, 0.0f, 0.05f);
        if (dt <= 0.0f) return;

        const bool jumpPressed = jumpInput > 0.35f;
        if (jumpPressed && !jumpWasPressed && grounded) {
            verticalVelocity = JUMP_SPEED;
            grounded = false;
        }
        jumpWasPressed = jumpPressed;

        Vec3 forward = camera.forward();
        forward.y = 0.0f;
        forward = normalize(forward);
        Vec3 right = camera.right();
        right.y = 0.0f;
        right = normalize(right);
        Vec3 wish = forward * forwardInput + right * rightInput;
        const float wishLength = length(wish);
        if (wishLength > 1.0f) wish = wish / wishLength;

        const float speed = std::clamp(movementSpeed, 0.5f, 12.0f);
        const float dx = wish.x * speed * dt;
        const float dz = wish.z * speed * dt;
        float foot = camera.position.y - PLAYER_HEIGHT;

        // Sweep the player in short horizontal increments so thin imported
        // walls cannot be skipped in one low-frame-rate movement update.
        const float maxStep = PLAYER_RADIUS * 0.5f;
        const int movementSteps = std::max(1, static_cast<int>(std::ceil(
                std::max(std::fabs(dx), std::fabs(dz)) / maxStep)));
        const float stepX = dx / static_cast<float>(movementSteps);
        const float stepZ = dz / static_cast<float>(movementSteps);
        for (int step = 0; step < movementSteps; ++step) {
            const float nextX = camera.position.x + stepX;
            if (!hasWallCollision(scene, customMeshes, nextX, foot, camera.position.z))
                camera.position.x = nextX;

            const float nextZ = camera.position.z + stepZ;
            if (!hasWallCollision(scene, customMeshes, camera.position.x, foot, nextZ))
                camera.position.z = nextZ;
        }

        const float oldFoot = foot;
        verticalVelocity -= GRAVITY * dt;
        foot += verticalVelocity * dt;
        grounded = false;

        for (const SceneObject& object : scene.getObjects()) {
            if (!object.visible || !object.isStatic) continue;
            const Aabb box = boundsFor(object, customMeshes);
            if (!box.valid || !overlapsHorizontal(camera.position.x, camera.position.z, box))
                continue;

            auto mesh = customMeshes.find(object.id);
            if (mesh != customMeshes.end()) {
                float surface = 0.0f;
                if (verticalVelocity <= 0.0f &&
                    meshSurfaceHeightAtXZ(object, mesh->second, camera.position.x,
                                          camera.position.z, foot, oldFoot + 0.12f,
                                          true, surface) &&
                    oldFoot >= surface - 0.12f && foot <= surface) {
                    foot = surface;
                    verticalVelocity = 0.0f;
                    grounded = true;
                }
                float ceiling = 0.0f;
                if (verticalVelocity > 0.0f &&
                    meshSurfaceHeightAtXZ(object, mesh->second, camera.position.x,
                                          camera.position.z,
                                          oldFoot + PLAYER_HEIGHT - 0.08f,
                                          foot + PLAYER_HEIGHT, false, ceiling) &&
                    oldFoot + PLAYER_HEIGHT <= ceiling + 0.08f &&
                    foot + PLAYER_HEIGHT >= ceiling) {
                    foot = ceiling - PLAYER_HEIGHT;
                    verticalVelocity = 0.0f;
                }
                continue;
            }

            if (verticalVelocity <= 0.0f &&
                oldFoot >= box.max.y - 0.12f && foot <= box.max.y) {
                foot = box.max.y;
                verticalVelocity = 0.0f;
                grounded = true;
            }
            if (verticalVelocity > 0.0f &&
                oldFoot + PLAYER_HEIGHT <= box.min.y + 0.08f &&
                foot + PLAYER_HEIGHT >= box.min.y) {
                foot = box.min.y - PLAYER_HEIGHT;
                verticalVelocity = 0.0f;
            }
        }

        camera.position.y = foot + PLAYER_HEIGHT;
        camera.target = camera.position + camera.forward() * 10.0f;
    }
};

} // namespace nova
