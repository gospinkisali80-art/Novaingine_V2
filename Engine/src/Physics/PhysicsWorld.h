#pragma once

#include <algorithm>
#include <cmath>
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

        Vec3 p(
            point.x,
            point.y * cx - point.z * sx,
            point.y * sx + point.z * cx
        );
        p = Vec3(
            p.x * cy + p.z * sy,
            p.y,
            -p.x * sy + p.z * cy
        );
        return Vec3(
            p.x * cz - p.y * sz,
            p.x * sz + p.y * cz,
            p.z
        );
    }

    static Aabb boundsFor(const SceneObject& object, const Mesh* customMesh = nullptr) {
        Aabb result;
        const Vec3 half(
            std::fabs(object.transform.scale.x) * 0.5f,
            std::fabs(object.transform.scale.y) * 0.5f,
            std::fabs(object.transform.scale.z) * 0.5f
        );

        if (object.primitive == PrimitiveType::Plane) {
            result.min = Vec3(
                object.transform.position.x - half.x,
                object.transform.position.y - 0.025f,
                object.transform.position.z - half.z
            );
            result.max = Vec3(
                object.transform.position.x + half.x,
                object.transform.position.y + 0.025f,
                object.transform.position.z + half.z
            );
            result.valid = true;
            return result;
        }

        const float maxFloat = 3.402823466e+38F;
        result.min = Vec3(maxFloat, maxFloat, maxFloat);
        result.max = Vec3(-maxFloat, -maxFloat, -maxFloat);

        Vec3 localMin(-0.5f, -0.5f, -0.5f);
        Vec3 localMax(0.5f, 0.5f, 0.5f);
        if (customMesh && customMesh->getBounds().valid) {
            localMin = customMesh->getBounds().minimum;
            localMax = customMesh->getBounds().maximum;
        }

        // Imported GLB objects use their real vertex bounds rather than the
        // default unit-cube primitive bounds. This keeps collision aligned
        // with the visible model after centering and object transforms.
        for (int ix = 0; ix <= 1; ++ix) {
            for (int iy = 0; iy <= 1; ++iy) {
                for (int iz = 0; iz <= 1; ++iz) {
                    Vec3 corner(
                        (ix ? localMax.x : localMin.x) * object.transform.scale.x,
                        (iy ? localMax.y : localMin.y) * object.transform.scale.y,
                        (iz ? localMax.z : localMin.z) * object.transform.scale.z
                    );
                    corner = rotatePoint(corner, object.transform.rotation);
                    corner = corner + object.transform.position;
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

    static bool terrainHeightAt(
        const SceneObject& object, const Mesh& mesh,
        float worldX, float worldZ, float& worldHeight
    ) {
        const auto& vertices = mesh.getVertices();
        const Bounds& bounds = mesh.getBounds();
        const int grid = static_cast<int>(std::sqrt(static_cast<double>(vertices.size())));
        if (!bounds.valid || grid < 2 || static_cast<size_t>(grid * grid) != vertices.size()) return false;
        const float sx = std::max(0.0001f, std::fabs(object.transform.scale.x));
        const float sz = std::max(0.0001f, std::fabs(object.transform.scale.z));
        const float localX = (worldX - object.transform.position.x) / object.transform.scale.x;
        const float localZ = (worldZ - object.transform.position.z) / object.transform.scale.z;
        const float u = (localX - bounds.minimum.x) / std::max(0.0001f, bounds.maximum.x - bounds.minimum.x);
        const float v = (localZ - bounds.minimum.z) / std::max(0.0001f, bounds.maximum.z - bounds.minimum.z);
        if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) return false;
        const float gx = u * (grid - 1);
        const float gz = v * (grid - 1);
        const int x0 = std::clamp(static_cast<int>(gx), 0, grid - 2);
        const int z0 = std::clamp(static_cast<int>(gz), 0, grid - 2);
        const float tx = gx - x0;
        const float tz = gz - z0;
        const float h00 = vertices[static_cast<size_t>(z0 * grid + x0)].position.y;
        const float h10 = vertices[static_cast<size_t>(z0 * grid + x0 + 1)].position.y;
        const float h01 = vertices[static_cast<size_t>((z0 + 1) * grid + x0)].position.y;
        const float h11 = vertices[static_cast<size_t>((z0 + 1) * grid + x0 + 1)].position.y;
        const float h0 = h00 + (h10 - h00) * tx;
        const float h1 = h01 + (h11 - h01) * tx;
        worldHeight = object.transform.position.y
            + (h0 + (h1 - h0) * tz) * object.transform.scale.y;
        (void)sx;
        (void)sz;
        return true;
    }

    static bool overlapsHorizontal(
        float x, float z, const Aabb& box
    ) {
        return
            x + PLAYER_RADIUS > box.min.x &&
            x - PLAYER_RADIUS < box.max.x &&
            z + PLAYER_RADIUS > box.min.z &&
            z - PLAYER_RADIUS < box.max.z;
    }

    static bool overlapsBody(
        float x, float foot, float z, const Aabb& box
    ) {
        return overlapsHorizontal(x, z, box) &&
            foot + PLAYER_HEIGHT > box.min.y + 0.001f &&
            foot < box.max.y - 0.001f;
    }

    static float segmentDistanceSquaredXZ(
        float px, float pz, const Vec3& a, const Vec3& b
    ) {
        const float dx = b.x - a.x;
        const float dz = b.z - a.z;
        const float lengthSquared = dx * dx + dz * dz;
        const float t = lengthSquared > 0.0000001f
            ? std::clamp(((px - a.x) * dx + (pz - a.z) * dz) / lengthSquared, 0.0f, 1.0f)
            : 0.0f;
        const float ex = px - (a.x + dx * t);
        const float ez = pz - (a.z + dz * t);
        return ex * ex + ez * ez;
    }

    static bool triangleTouchesPlayer(
        float x, float foot, float z,
        const Vec3& a, const Vec3& b, const Vec3& c
    ) {
        const float minY = std::min(a.y, std::min(b.y, c.y));
        const float maxY = std::max(a.y, std::max(b.y, c.y));
        if (maxY <= foot + 0.05f || minY >= foot + PLAYER_HEIGHT - 0.05f) return false;

        const float minX = std::min(a.x, std::min(b.x, c.x)) - PLAYER_RADIUS;
        const float maxX = std::max(a.x, std::max(b.x, c.x)) + PLAYER_RADIUS;
        const float minZ = std::min(a.z, std::min(b.z, c.z)) - PLAYER_RADIUS;
        const float maxZ = std::max(a.z, std::max(b.z, c.z)) + PLAYER_RADIUS;
        if (x < minX || x > maxX || z < minZ || z > maxZ) return false;

        const float ab = (b.x-a.x)*(z-a.z) - (b.z-a.z)*(x-a.x);
        const float bc = (c.x-b.x)*(z-b.z) - (c.z-b.z)*(x-b.x);
        const float ca = (a.x-c.x)*(z-c.z) - (a.z-c.z)*(x-c.x);
        const bool inside = (ab >= 0.0f && bc >= 0.0f && ca >= 0.0f) ||
                            (ab <= 0.0f && bc <= 0.0f && ca <= 0.0f);
        if (inside) return true;

        const float radiusSquared = PLAYER_RADIUS * PLAYER_RADIUS;
        return segmentDistanceSquaredXZ(x,z,a,b) <= radiusSquared ||
               segmentDistanceSquaredXZ(x,z,b,c) <= radiusSquared ||
               segmentDistanceSquaredXZ(x,z,c,a) <= radiusSquared;
    }

    static bool customMeshWallCollision(
        const SceneObject& object, const Mesh& mesh,
        float x, float foot, float z
    ) {
        const auto& vertices = mesh.getVertices();
        const auto& indices = mesh.getIndices();
        const Aabb broad = boundsFor(object, &mesh);
        if (!broad.valid || !overlapsBody(x, foot, z, broad)) return false;

        for (size_t i = 0; i + 2 < indices.size(); i += 3) {
            const uint32_t ia = indices[i], ib = indices[i+1], ic = indices[i+2];
            if (ia >= vertices.size() || ib >= vertices.size() || ic >= vertices.size()) continue;
            auto toWorld = [&](const Vec3& local) {
                Vec3 scaled(local.x*object.transform.scale.x,
                            local.y*object.transform.scale.y,
                            local.z*object.transform.scale.z);
                return rotatePoint(scaled, object.transform.rotation) + object.transform.position;
            };
            const Vec3 a = toWorld(vertices[ia].position);
            const Vec3 b = toWorld(vertices[ib].position);
            const Vec3 c = toWorld(vertices[ic].position);
            if (triangleTouchesPlayer(x, foot, z, a, b, c)) return true;
        }
        return false;
    }

    static bool hasWallCollision(
        const Scene& scene,
        const std::unordered_map<uint32_t, Mesh>& customMeshes,
        float x, float foot, float z
    ) {
        for (const SceneObject& object : scene.getObjects()) {
            if (!object.visible || !object.isStatic) continue;
            if (object.primitive == PrimitiveType::Plane || object.name == "Terrain Landscape") continue;

            auto meshIt = customMeshes.find(object.id);
            if (meshIt != customMeshes.end()) {
                // Imported/edited meshes collide only where triangles actually
                // exist. The old whole-object AABB incorrectly filled every
                // doorway, arch and extruded hollow with invisible collision.
                if (customMeshWallCollision(object, meshIt->second, x, foot, z)) return true;
                continue;
            }

            const Aabb box = boundsFor(object);
            if (!box.valid) continue;
            const float objectHeight = box.max.y - box.min.y;
            if (objectHeight <= 0.12f) continue;
            if (overlapsBody(x, foot, z, box)) return true;
        }
        return false;
    }

    static void step(
        const Scene& scene,
        const std::unordered_map<uint32_t, Mesh>& customMeshes,
        Camera& camera,
        float forwardInput,
        float rightInput,
        float jumpInput,
        float deltaTime,
        float movementSpeed,
        float& verticalVelocity,
        bool& grounded,
        bool& jumpWasPressed
    ) {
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

        float nextX = camera.position.x + dx;
        if (!hasWallCollision(scene, customMeshes, nextX, foot, camera.position.z)) {
            camera.position.x = nextX;
        }

        float nextZ = camera.position.z + dz;
        if (!hasWallCollision(scene, customMeshes, camera.position.x, foot, nextZ)) {
            camera.position.z = nextZ;
        }

        const float oldFoot = foot;
        verticalVelocity -= GRAVITY * dt;
        foot += verticalVelocity * dt;
        grounded = false;

        for (const SceneObject& object : scene.getObjects()) {
            if (!object.visible || !object.isStatic) continue;
            auto meshIt = customMeshes.find(object.id);
            const Mesh* customMesh = meshIt == customMeshes.end() ? nullptr : &meshIt->second;
            if (object.name == "Terrain Landscape" && customMesh) {
                float terrainY = 0.0f;
                if (terrainHeightAt(object, *customMesh, camera.position.x, camera.position.z, terrainY)
                        && verticalVelocity <= 0.0f && oldFoot >= terrainY - 0.18f && foot <= terrainY) {
                    foot = terrainY;
                    verticalVelocity = 0.0f;
                    grounded = true;
                }
                continue;
            }
            const Aabb box = boundsFor(object, customMesh);
            if (!box.valid || box.max.y-box.min.y<=0.12f
                    || !overlapsHorizontal(camera.position.x,camera.position.z,box)) {
                continue;
            }

            // Land on the top face of floors and solid platforms.
            if (verticalVelocity <= 0.0f &&
                oldFoot >= box.max.y - 0.12f &&
                foot <= box.max.y) {
                foot = box.max.y;
                verticalVelocity = 0.0f;
                grounded = true;
            }

            // Stop the player from rising through a ceiling.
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
