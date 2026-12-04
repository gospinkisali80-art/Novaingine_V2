#pragma once

#include <algorithm>
#include <cmath>
#include <limits>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "../Scene/Scene.h"
#include "PhysicsCollision.h"

namespace nova {

// Fixed-step, CPU rigid-body foundation for box colliders. It is intentionally
// independent of rendering and can be tested on desktop CI without GLES.
class RigidBodyWorld {
public:
    static constexpr float FIXED_STEP = 1.0f / 60.0f;
    static constexpr float GRAVITY = 9.81f;
    static constexpr int MAX_SUBSTEPS = 8;
    static constexpr int SOLVER_ITERATIONS = 4;

    struct BodyState {
        Vec3 velocity;
        Vec3 angularVelocity;
        float mass = 1.0f;
        float restitution = 0.05f;
        float friction = 0.8f;
    };

    struct Aabb {
        Vec3 minimum;
        Vec3 maximum;
    };

    void reset() {
        bodies_.clear();
        colliders_.clear();
        constraints_.clear();
        accumulator_ = 0.0f;
    }

    void removeBody(uint32_t objectId) {
        bodies_.erase(objectId);
        colliders_.erase(objectId);
        constraints_.erase(std::remove_if(constraints_.begin(), constraints_.end(), [objectId](const DistanceConstraint& c) { return c.bodyA == objectId || c.bodyB == objectId; }), constraints_.end());
    }

    bool setBodyProperties(uint32_t objectId, float mass,
                           float restitution, float friction) {
        if (objectId == 0 || !std::isfinite(mass) || mass <= 0.0f ||
            !std::isfinite(restitution) || !std::isfinite(friction)) {
            return false;
        }
        BodyState& body = bodies_[objectId];
        body.mass = std::clamp(mass, 0.001f, 1000000.0f);
        body.restitution = std::clamp(restitution, 0.0f, 1.0f);
        body.friction = std::clamp(friction, 0.0f, 2.0f);
        return true;
    }


    bool setCollider(uint32_t objectId, physics::ColliderType type,
                     float radius = 0.5f, float halfHeight = 0.5f) {
        if (objectId == 0 || !physics::validRadius(radius) ||
            !std::isfinite(halfHeight) || halfHeight < 0.0f) return false;
        colliders_[objectId] = Collider{type, radius, halfHeight};
        return true;
    }

    bool setAngularVelocity(uint32_t objectId, const Vec3& velocity) {
        if (objectId == 0 || !finite(velocity)) return false;
        bodies_[objectId].angularVelocity = velocity;
        return true;
    }

    bool addDistanceConstraint(const DistanceConstraint& c) {
        if (c.bodyA == 0 || c.bodyB == 0 || c.bodyA == c.bodyB ||
            !std::isfinite(c.restLength) || c.restLength < 0.0f ||
            !std::isfinite(c.stiffness) || !std::isfinite(c.damping)) return false;
        DistanceConstraint copy = c;
        copy.stiffness = std::clamp(copy.stiffness, 0.0f, 1.0f);
        copy.damping = std::clamp(copy.damping, 0.0f, 1.0f);
        constraints_.push_back(copy);
        return true;
    }

    void clearConstraints() { constraints_.clear(); }

    bool setVelocity(uint32_t objectId, const Vec3& velocity) {
        if (objectId == 0 || !finite(velocity)) return false;
        bodies_[objectId].velocity = velocity;
        return true;
    }

    bool applyImpulse(uint32_t objectId, const Vec3& impulse) {
        if (objectId == 0 || !finite(impulse)) return false;
        BodyState& body = bodies_[objectId];
        body.velocity = body.velocity + impulse / body.mass;
        return true;
    }

    const BodyState* bodyState(uint32_t objectId) const {
        const auto found = bodies_.find(objectId);
        return found == bodies_.end() ? nullptr : &found->second;
    }

    // Scene objects marked isStatic=false are simulated while the game is
    // running. Static objects remain unchanged and act as collision geometry.
    void step(Scene& scene, float frameDeltaTime) {
        if (!std::isfinite(frameDeltaTime) || frameDeltaTime <= 0.0f) return;
        accumulator_ += std::clamp(frameDeltaTime, 0.0f, 0.25f);

        int substeps = 0;
        while (accumulator_ >= FIXED_STEP && substeps < MAX_SUBSTEPS) {
            stepFixed(scene, FIXED_STEP);
            accumulator_ -= FIXED_STEP;
            ++substeps;
        }

        // Drop excess accumulated time rather than spiralling on a slow phone.
        if (substeps == MAX_SUBSTEPS && accumulator_ >= FIXED_STEP)
            accumulator_ = std::fmod(accumulator_, FIXED_STEP);
    }

    static Aabb worldBounds(const SceneObject& object) {
        const Vec3 half(std::max(0.005f, std::fabs(object.transform.scale.x) * 0.5f),
                        std::max(0.005f, std::fabs(object.transform.scale.y) * 0.5f),
                        std::max(0.005f, std::fabs(object.transform.scale.z) * 0.5f));
        Aabb result;
        result.minimum = Vec3( std::numeric_limits<float>::max(),
                               std::numeric_limits<float>::max(),
                               std::numeric_limits<float>::max());
        result.maximum = Vec3(-std::numeric_limits<float>::max(),
                              -std::numeric_limits<float>::max(),
                              -std::numeric_limits<float>::max());
        for (int ix = -1; ix <= 1; ix += 2) {
            for (int iy = -1; iy <= 1; iy += 2) {
                for (int iz = -1; iz <= 1; iz += 2) {
                    Vec3 corner(half.x * static_cast<float>(ix),
                                half.y * static_cast<float>(iy),
                                half.z * static_cast<float>(iz));
                    corner = rotate(corner, object.transform.rotation) +
                             object.transform.position;
                    result.minimum.x = std::min(result.minimum.x, corner.x);
                    result.minimum.y = std::min(result.minimum.y, corner.y);
                    result.minimum.z = std::min(result.minimum.z, corner.z);
                    result.maximum.x = std::max(result.maximum.x, corner.x);
                    result.maximum.y = std::max(result.maximum.y, corner.y);
                    result.maximum.z = std::max(result.maximum.z, corner.z);
                }
            }
        }
        return result;
    }

private:
    std::unordered_map<uint32_t, BodyState> bodies_;
    std::unordered_map<uint32_t, Collider> colliders_;
    std::vector<DistanceConstraint> constraints_;
    float accumulator_ = 0.0f;

    static bool finite(const Vec3& value) {
        return std::isfinite(value.x) && std::isfinite(value.y) &&
               std::isfinite(value.z);
    }

    static Vec3 rotate(const Vec3& value, const Vec3& degrees) {
        constexpr float k = 0.017453292519943295f;
        const float x = degrees.x * k;
        const float y = degrees.y * k;
        const float z = degrees.z * k;
        const float cx = std::cos(x), sx = std::sin(x);
        const float cy = std::cos(y), sy = std::sin(y);
        const float cz = std::cos(z), sz = std::sin(z);
        const Vec3 rx(value.x, value.y * cx - value.z * sx,
                      value.y * sx + value.z * cx);
        const Vec3 ry(rx.x * cy + rx.z * sy, rx.y,
                      -rx.x * sy + rx.z * cy);
        return Vec3(ry.x * cz - ry.y * sz,
                    ry.x * sz + ry.y * cz, ry.z);
    }

    static bool contact(const Aabb& a, const Aabb& b,
                        Vec3& normal, float& penetration) {
        const float overlapX = std::min(a.maximum.x, b.maximum.x) -
                               std::max(a.minimum.x, b.minimum.x);
        const float overlapY = std::min(a.maximum.y, b.maximum.y) -
                               std::max(a.minimum.y, b.minimum.y);
        const float overlapZ = std::min(a.maximum.z, b.maximum.z) -
                               std::max(a.minimum.z, b.minimum.z);
        if (overlapX <= 0.0f || overlapY <= 0.0f || overlapZ <= 0.0f)
            return false;

        const Vec3 centerA = (a.minimum + a.maximum) * 0.5f;
        const Vec3 centerB = (b.minimum + b.maximum) * 0.5f;
        penetration = overlapX;
        normal = Vec3(centerA.x >= centerB.x ? 1.0f : -1.0f, 0, 0);
        if (overlapY < penetration) {
            penetration = overlapY;
            normal = Vec3(0, centerA.y >= centerB.y ? 1.0f : -1.0f, 0);
        }
        if (overlapZ < penetration) {
            penetration = overlapZ;
            normal = Vec3(0, 0, centerA.z >= centerB.z ? 1.0f : -1.0f);
        }
        return true;
    }

    static void solvePair(SceneObject& a, BodyState& bodyA,
                          SceneObject* b, BodyState* bodyB) {
        const Aabb boundsA = worldBounds(a);
        Aabb boundsB;
        float inverseMassB = 0.0f;
        if (b != nullptr) {
            boundsB = worldBounds(*b);
            if (bodyB != nullptr) inverseMassB = 1.0f / bodyB->mass;
        } else {
            return;
        }
        const float inverseMassA = 1.0f / bodyA.mass;
        const float inverseMassSum = inverseMassA + inverseMassB;
        if (inverseMassSum <= 0.0f) return;

        Vec3 normal;
        float penetration = 0.0f;
        if (!contact(boundsA, boundsB, normal, penetration)) return;

        const float correction = std::max(penetration - 0.001f, 0.0f) /
                                 inverseMassSum;
        a.transform.position = a.transform.position +
                               normal * (correction * inverseMassA);
        if (bodyB != nullptr) {
            b->transform.position = b->transform.position -
                                    normal * (correction * inverseMassB);
        }

        const Vec3 velocityB = bodyB ? bodyB->velocity : Vec3();
        const Vec3 relativeVelocity = bodyA.velocity - velocityB;
        const float normalSpeed = dot(relativeVelocity, normal);
        if (normalSpeed >= 0.0f) return;

        const float restitutionB = bodyB ? bodyB->restitution : 0.0f;
        const float restitution = std::min(bodyA.restitution, restitutionB);
        const float normalImpulseMagnitude =
            -(1.0f + restitution) * normalSpeed / inverseMassSum;
        const Vec3 normalImpulse = normal * normalImpulseMagnitude;
        bodyA.velocity = bodyA.velocity + normalImpulse * inverseMassA;
        if (bodyB != nullptr)
            bodyB->velocity = bodyB->velocity - normalImpulse * inverseMassB;

        const Vec3 updatedVelocityB = bodyB ? bodyB->velocity : Vec3();
        const Vec3 postImpulseRelative = bodyA.velocity - updatedVelocityB;
        Vec3 tangent = postImpulseRelative -
                       normal * dot(postImpulseRelative, normal);
        const float tangentLength = length(tangent);
        if (tangentLength > 1.0e-6f) {
            tangent = tangent / tangentLength;
            float tangentImpulseMagnitude =
                -dot(postImpulseRelative, tangent) / inverseMassSum;
            const float frictionB = bodyB ? bodyB->friction : 0.8f;
            const float friction = std::sqrt(bodyA.friction * frictionB);
            const float maxFriction = normalImpulseMagnitude * friction;
            tangentImpulseMagnitude = std::clamp(tangentImpulseMagnitude,
                                                  -maxFriction, maxFriction);
            const Vec3 frictionImpulse = tangent * tangentImpulseMagnitude;
            bodyA.velocity = bodyA.velocity + frictionImpulse * inverseMassA;
            if (bodyB != nullptr)
                bodyB->velocity = bodyB->velocity - frictionImpulse * inverseMassB;
        }
    }

    void stepFixed(Scene& scene, float dt) {
        std::vector<SceneObject*> dynamicObjects;
        std::vector<SceneObject*> staticObjects;
        std::unordered_set<uint32_t> activeIds;
        dynamicObjects.reserve(scene.objectCount());
        staticObjects.reserve(scene.objectCount());

        for (SceneObject& object : scene.getObjects()) {
            if (!object.visible) continue;
            if (object.isStatic) {
                staticObjects.push_back(&object);
            } else {
                dynamicObjects.push_back(&object);
                activeIds.insert(object.id);
                BodyState& body = bodies_[object.id];
                body.velocity.y -= GRAVITY * dt;
                object.transform.position = object.transform.position +
                                            body.velocity * dt;
                object.transform.rotation = object.transform.rotation +
                                            body.angularVelocity * dt;
            }
        }

        for (auto it = bodies_.begin(); it != bodies_.end();) {
            if (activeIds.find(it->first) == activeIds.end())
                it = bodies_.erase(it);
            else
                ++it;
        }

        for (int iteration = 0; iteration < SOLVER_ITERATIONS; ++iteration) {
            for (SceneObject* dynamicObject : dynamicObjects) {
                BodyState& body = bodies_[dynamicObject->id];
                for (SceneObject* staticObject : staticObjects)
                    solvePair(*dynamicObject, body, staticObject, nullptr);
            }
            for (size_t i = 0; i < dynamicObjects.size(); ++i) {
                for (size_t j = i + 1; j < dynamicObjects.size(); ++j) {
                    SceneObject& a = *dynamicObjects[i];
                    SceneObject& b = *dynamicObjects[j];
                    solvePair(a, bodies_[a.id], &b, &bodies_[b.id]);
                }
            }
        }
    }
};

} // namespace nova
