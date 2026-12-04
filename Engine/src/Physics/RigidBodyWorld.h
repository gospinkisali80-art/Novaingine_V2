#pragma once

#include <algorithm>
#include <cmath>
#include <limits>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "../Scene/Scene.h"
#include "../Geometry/Mesh.h"
#include "PhysicsCollision.h"
#include "PhysicsAcceleration.h"

namespace nova {

// Fixed-step, CPU rigid-body foundation for box colliders. It is intentionally
// independent of rendering and can be tested on desktop CI without GLES.
class RigidBodyWorld {
public:
    using MeshMap = std::unordered_map<uint32_t, Mesh>;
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

    struct Collider {
        physics::ColliderType type = physics::ColliderType::Box;
        float radius = 0.5f;
        float halfHeight = 0.5f;
    };

    enum class ConstraintType : uint8_t { Distance, Spring, BallSocket, Fixed, Hinge, Slider };

    struct DistanceConstraint {
        uint32_t bodyA = 0;
        uint32_t bodyB = 0;
        Vec3 localAnchorA;
        Vec3 localAnchorB;
        Vec3 localAxisA{1.0f,0.0f,0.0f};
        Vec3 localAxisB{1.0f,0.0f,0.0f};
        Vec3 referenceRotation;
        float restLength = 1.0f;
        float stiffness = 0.85f;
        float damping = 0.08f;
        float minimumLimit = -180.0f;
        float maximumLimit = 180.0f;
        float motorSpeed = 0.0f;
        float maximumMotorForce = 0.0f;
        ConstraintType type = ConstraintType::Distance;
        bool limitsEnabled = false;
        bool motorEnabled = false;
        bool enabled = true;
    };

    void reset() {
        bodies_.clear();
        colliders_.clear();
        constraints_.clear();
        triangleBvhs_.clear();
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
            !std::isfinite(c.stiffness) || !std::isfinite(c.damping) ||
            !std::isfinite(c.minimumLimit) || !std::isfinite(c.maximumLimit) ||
            !std::isfinite(c.motorSpeed) || !std::isfinite(c.maximumMotorForce) ||
            !finite(c.localAnchorA) || !finite(c.localAnchorB) ||
            !finite(c.localAxisA) || !finite(c.localAxisB) ||
            !finite(c.referenceRotation) || c.maximumLimit < c.minimumLimit ||
            c.maximumMotorForce < 0.0f) return false;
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
        const MeshMap emptyMeshes;
        step(scene, emptyMeshes, frameDeltaTime);
    }

    void step(Scene& scene, const MeshMap& customMeshes, float frameDeltaTime) {
        if (!std::isfinite(frameDeltaTime) || frameDeltaTime <= 0.0f) return;
        accumulator_ += std::clamp(frameDeltaTime, 0.0f, 0.25f);

        int substeps = 0;
        while (accumulator_ >= FIXED_STEP && substeps < MAX_SUBSTEPS) {
            stepFixed(scene, customMeshes, FIXED_STEP);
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
    struct CachedTriangleBvh { size_t vertexCount=0; size_t indexCount=0; physics::StaticTriangleBvh tree; };
    std::unordered_map<uint32_t, CachedTriangleBvh> triangleBvhs_;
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


    Collider colliderFor(uint32_t id) const {
        const auto found = colliders_.find(id);
        return found == colliders_.end() ? Collider{} : found->second;
    }

    static physics::Aabb collisionBounds(const Aabb& value) {
        return {value.minimum, value.maximum};
    }

    static physics::Sphere sphereFor(const SceneObject& object, const Collider& collider) {
        const float scale = std::max(std::fabs(object.transform.scale.x),
                std::max(std::fabs(object.transform.scale.y), std::fabs(object.transform.scale.z)));
        return {object.transform.position, collider.radius * scale};
    }

    static physics::Capsule capsuleFor(const SceneObject& object, const Collider& collider) {
        const float radiusScale = std::max(std::fabs(object.transform.scale.x),
                                           std::fabs(object.transform.scale.z));
        const float halfHeight = collider.halfHeight * std::fabs(object.transform.scale.y);
        const Vec3 axis = rotate(Vec3(0.0f, halfHeight, 0.0f), object.transform.rotation);
        return {object.transform.position - axis, object.transform.position + axis,
                collider.radius * radiusScale};
    }

    physics::Contact shapeContact(const SceneObject& a, const SceneObject& b) const {
        const Collider ca = colliderFor(a.id);
        const Collider cb = colliderFor(b.id);
        if (ca.type == physics::ColliderType::Sphere && cb.type == physics::ColliderType::Sphere)
            return physics::sphereSphere(sphereFor(a, ca), sphereFor(b, cb));
        if (ca.type == physics::ColliderType::Sphere && cb.type == physics::ColliderType::Box)
            return physics::sphereAabb(sphereFor(a, ca), collisionBounds(worldBounds(b)));
        if (ca.type == physics::ColliderType::Box && cb.type == physics::ColliderType::Sphere) {
            physics::Contact hit = physics::sphereAabb(sphereFor(b, cb), collisionBounds(worldBounds(a)));
            hit.normal = hit.normal * -1.0f;
            return hit;
        }
        if (ca.type == physics::ColliderType::Capsule && cb.type == physics::ColliderType::Box)
            return physics::capsuleAabb(capsuleFor(a, ca), collisionBounds(worldBounds(b)));
        if (ca.type == physics::ColliderType::Box && cb.type == physics::ColliderType::Capsule) {
            physics::Contact hit = physics::capsuleAabb(capsuleFor(b, cb), collisionBounds(worldBounds(a)));
            hit.normal = hit.normal * -1.0f;
            return hit;
        }
        Vec3 normal;
        float penetration = 0.0f;
        if (!contact(worldBounds(a), worldBounds(b), normal, penetration)) return {};
        return {normal, (a.transform.position + b.transform.position) * 0.5f,
                penetration, true};
    }

    static void resolveShapeContact(SceneObject& a, BodyState& bodyA,
                                    SceneObject* b, BodyState* bodyB,
                                    const physics::Contact& hit) {
        if (!hit.hit || hit.penetration <= 0.0f) return;
        const float invA = 1.0f / bodyA.mass;
        const float invB = bodyB ? 1.0f / bodyB->mass : 0.0f;
        const float invSum = invA + invB;
        if (invSum <= 0.0f) return;
        const float correction = std::max(hit.penetration - 0.001f, 0.0f) * 0.82f / invSum;
        a.transform.position = a.transform.position + hit.normal * (correction * invA);
        if (b && bodyB)
            b->transform.position = b->transform.position - hit.normal * (correction * invB);

        const Vec3 velocityB = bodyB ? bodyB->velocity : Vec3();
        const Vec3 relative = bodyA.velocity - velocityB;
        const float normalSpeed = dot(relative, hit.normal);
        if (normalSpeed >= 0.0f) return;
        const float restitutionB = bodyB ? bodyB->restitution : 0.05f;
        const float impulseMagnitude = -(1.0f + std::min(bodyA.restitution, restitutionB)) *
                                       normalSpeed / invSum;
        const Vec3 normalImpulse = hit.normal * impulseMagnitude;
        bodyA.velocity = bodyA.velocity + normalImpulse * invA;
        if (bodyB) bodyB->velocity = bodyB->velocity - normalImpulse * invB;

        const Vec3 rA = hit.point - a.transform.position;
        const float inertiaA = 1.0f / std::max(bodyA.mass * 0.4f, 0.01f);
        bodyA.angularVelocity = bodyA.angularVelocity +
                cross(rA, normalImpulse) * (inertiaA * 0.08f);

        const Vec3 velocityAfter = bodyA.velocity - (bodyB ? bodyB->velocity : Vec3());
        Vec3 tangent = velocityAfter - hit.normal * dot(velocityAfter, hit.normal);
        const float tangentLength = length(tangent);
        if (tangentLength > 1.0e-6f) {
            tangent = tangent / tangentLength;
            const float frictionB = bodyB ? bodyB->friction : 0.8f;
            float jt = -dot(velocityAfter, tangent) / invSum;
            const float maxJt = impulseMagnitude *
                    std::sqrt(std::max(0.0f, bodyA.friction * frictionB));
            jt = std::clamp(jt, -maxJt, maxJt);
            const Vec3 frictionImpulse = tangent * jt;
            bodyA.velocity = bodyA.velocity + frictionImpulse * invA;
            bodyA.angularVelocity = bodyA.angularVelocity +
                    cross(rA, frictionImpulse) * inertiaA;
            if (bodyB) {
                bodyB->velocity = bodyB->velocity - frictionImpulse * invB;
                const Vec3 rB = hit.point - b->transform.position;
                bodyB->angularVelocity = bodyB->angularVelocity -
                        cross(rB, frictionImpulse) *
                        (1.0f / std::max(bodyB->mass * 0.4f, 0.01f));
            }
        }
    }

    static Vec3 meshWorldPoint(const SceneObject& object, const Vec3& point) {
        return rotate(Vec3(point.x * object.transform.scale.x,
                                point.y * object.transform.scale.y,
                                point.z * object.transform.scale.z),
                           object.transform.rotation) + object.transform.position;
    }

    const physics::StaticTriangleBvh& triangleBvh(uint32_t objectId,const Mesh& mesh) {
        CachedTriangleBvh& cached=triangleBvhs_[objectId];
        if(cached.vertexCount!=mesh.vertexCount()||cached.indexCount!=mesh.indexCount()||cached.tree.empty()){
            cached.tree.build(mesh);cached.vertexCount=mesh.vertexCount();cached.indexCount=mesh.indexCount();
        }
        return cached.tree;
    }

    static Vec3 inverseRotate(const Vec3& value,const Vec3& degrees) {
        constexpr float k=0.017453292519943295f;
        const float x=-degrees.x*k,y=-degrees.y*k,z=-degrees.z*k;
        const float cz=std::cos(z),sz=std::sin(z),cy=std::cos(y),sy=std::sin(y),cx=std::cos(x),sx=std::sin(x);
        const Vec3 rz(value.x*cz-value.y*sz,value.x*sz+value.y*cz,value.z);
        const Vec3 ry(rz.x*cy-rz.z*sy,rz.y,rz.x*sy+rz.z*cy);
        return Vec3(ry.x,ry.y*cx-ry.z*sx,ry.y*sx+ry.z*cx);
    }

    static Vec3 meshLocalPoint(const SceneObject& object,const Vec3& world) {
        const Vec3 p=inverseRotate(world-object.transform.position,object.transform.rotation);
        const Vec3 s=object.transform.scale;
        return Vec3(p.x/(std::fabs(s.x)>1.0e-6f?s.x:1.0f),p.y/(std::fabs(s.y)>1.0e-6f?s.y:1.0f),p.z/(std::fabs(s.z)>1.0e-6f?s.z:1.0f));
    }
    void solveMeshCollision(SceneObject& dynamicObject, BodyState& body,
                            const SceneObject& meshObject, const Mesh& mesh, const physics::StaticTriangleBvh& bvh) {
        const Collider collider = colliderFor(dynamicObject.id);
        physics::Sphere sphere = sphereFor(dynamicObject, collider);
        physics::Capsule capsule = capsuleFor(dynamicObject, collider);
        if (collider.type == physics::ColliderType::Box) {
            const Vec3 half(std::fabs(dynamicObject.transform.scale.x) * 0.5f,
                            std::fabs(dynamicObject.transform.scale.y) * 0.5f,
                            std::fabs(dynamicObject.transform.scale.z) * 0.5f);
            sphere.radius = length(half);
        }
        const auto& vertices = mesh.getVertices();
        const auto& indices = mesh.getIndices();
        const Bounds& localMeshBounds = mesh.getBounds();
        if (!localMeshBounds.valid) return;
        Aabb meshBounds;
        meshBounds.minimum = Vec3(std::numeric_limits<float>::max(),
                              std::numeric_limits<float>::max(),
                              std::numeric_limits<float>::max());
        meshBounds.maximum = Vec3(-std::numeric_limits<float>::max(),
                              -std::numeric_limits<float>::max(),
                              -std::numeric_limits<float>::max());
        for (int x = 0; x < 2; ++x) for (int y = 0; y < 2; ++y) for (int z = 0; z < 2; ++z) {
            const Vec3 corner(x ? localMeshBounds.maximum.x : localMeshBounds.minimum.x,
                              y ? localMeshBounds.maximum.y : localMeshBounds.minimum.y,
                              z ? localMeshBounds.maximum.z : localMeshBounds.minimum.z);
            const Vec3 world = meshWorldPoint(meshObject, corner);
            meshBounds.minimum.x = std::min(meshBounds.minimum.x, world.x);
            meshBounds.minimum.y = std::min(meshBounds.minimum.y, world.y);
            meshBounds.minimum.z = std::min(meshBounds.minimum.z, world.z);
            meshBounds.maximum.x = std::max(meshBounds.maximum.x, world.x);
            meshBounds.maximum.y = std::max(meshBounds.maximum.y, world.y);
            meshBounds.maximum.z = std::max(meshBounds.maximum.z, world.z);
        }
        Vec3 bodyMinimum, bodyMaximum;
        if (collider.type == physics::ColliderType::Capsule) {
            bodyMinimum = Vec3(std::min(capsule.a.x, capsule.b.x) - capsule.radius,
                               std::min(capsule.a.y, capsule.b.y) - capsule.radius,
                               std::min(capsule.a.z, capsule.b.z) - capsule.radius);
            bodyMaximum = Vec3(std::max(capsule.a.x, capsule.b.x) + capsule.radius,
                               std::max(capsule.a.y, capsule.b.y) + capsule.radius,
                               std::max(capsule.a.z, capsule.b.z) + capsule.radius);
        } else {
            bodyMinimum = sphere.center - Vec3(sphere.radius, sphere.radius, sphere.radius);
            bodyMaximum = sphere.center + Vec3(sphere.radius, sphere.radius, sphere.radius);
        }
        if (bodyMaximum.x < meshBounds.minimum.x || bodyMinimum.x > meshBounds.maximum.x ||
            bodyMaximum.y < meshBounds.minimum.y || bodyMinimum.y > meshBounds.maximum.y ||
            bodyMaximum.z < meshBounds.minimum.z || bodyMinimum.z > meshBounds.maximum.z) return;

        physics::Aabb localQuery;
        localQuery.minimum=Vec3(std::numeric_limits<float>::max(),std::numeric_limits<float>::max(),std::numeric_limits<float>::max());
        localQuery.maximum=Vec3(-std::numeric_limits<float>::max(),-std::numeric_limits<float>::max(),-std::numeric_limits<float>::max());
        for(int x=0;x<2;x++)for(int y=0;y<2;y++)for(int z=0;z<2;z++){
            const Vec3 corner(x?bodyMaximum.x:bodyMinimum.x,y?bodyMaximum.y:bodyMinimum.y,z?bodyMaximum.z:bodyMinimum.z);
            const Vec3 local=meshLocalPoint(meshObject,corner);
            localQuery.minimum.x=std::min(localQuery.minimum.x,local.x);localQuery.minimum.y=std::min(localQuery.minimum.y,local.y);localQuery.minimum.z=std::min(localQuery.minimum.z,local.z);
            localQuery.maximum.x=std::max(localQuery.maximum.x,local.x);localQuery.maximum.y=std::max(localQuery.maximum.y,local.y);localQuery.maximum.z=std::max(localQuery.maximum.z,local.z);
        }
        std::vector<uint32_t> candidates;
        bvh.query(localQuery,candidates);
        for(uint32_t i:candidates){
            if(static_cast<size_t>(i)+2>=indices.size())continue;
            const uint32_t ia=indices[i],ib=indices[i+1],ic=indices[i+2];
            if (ia >= vertices.size() || ib >= vertices.size() || ic >= vertices.size()) continue;
            const physics::Triangle triangle{
                meshWorldPoint(meshObject, vertices[ia].position),
                meshWorldPoint(meshObject, vertices[ib].position),
                meshWorldPoint(meshObject, vertices[ic].position)};
            const physics::Contact hit = collider.type == physics::ColliderType::Capsule
                    ? physics::capsuleTriangle(capsule, triangle)
                    : physics::sphereTriangle(sphere, triangle);
            const Vec3 previousCenter = sphere.center;
            resolveShapeContact(dynamicObject, body, nullptr, nullptr, hit);
            const Vec3 displacement = dynamicObject.transform.position - previousCenter;
            sphere.center = dynamicObject.transform.position;
            capsule.a = capsule.a + displacement;
            capsule.b = capsule.b + displacement;
        }
    }

    void solveDistanceConstraints(Scene& scene) {
        for (const DistanceConstraint& c : constraints_) {
            if (!c.enabled) continue;
            SceneObject* a = scene.find(c.bodyA);
            SceneObject* b = scene.find(c.bodyB);
            if (!a || !b) continue;
            BodyState& bodyA = bodies_[a->id];
            BodyState& bodyB = bodies_[b->id];
            const float invA = a->isStatic ? 0.0f : 1.0f / bodyA.mass;
            const float invB = b->isStatic ? 0.0f : 1.0f / bodyB.mass;
            const float invSum = invA + invB;
            if (invSum <= 0.0f) continue;
            const Vec3 anchorA = a->transform.position + rotate(c.localAnchorA, a->transform.rotation);
            const Vec3 anchorB = b->transform.position + rotate(c.localAnchorB, b->transform.rotation);
            const Vec3 delta = anchorB - anchorA;
            const float distance = length(delta);
            const Vec3 axis = distance > 1.0e-6f ? delta / distance : Vec3(1,0,0);
            Vec3 linearError;
            if (c.type == ConstraintType::Distance || c.type == ConstraintType::Spring) {
                const float error = distance - c.restLength;
                const float factor = c.type == ConstraintType::Spring ? c.stiffness * 0.35f : c.stiffness;
                linearError = axis * error * factor;
            } else if (c.type == ConstraintType::Slider) {
                Vec3 slideAxis = normalize(rotate(c.localAxisA, a->transform.rotation));
                if (length(slideAxis) < 1.0e-5f) slideAxis = Vec3(1,0,0);
                const float along = dot(delta, slideAxis);
                float allowed = along;
                if (c.limitsEnabled) allowed = std::clamp(along, c.minimumLimit, c.maximumLimit);
                linearError = (delta - slideAxis * allowed) * c.stiffness;
                if (c.motorEnabled && c.maximumMotorForce > 0.0f) {
                    const float speed = dot(bodyB.velocity - bodyA.velocity, slideAxis);
                    const float impulse = std::clamp(c.motorSpeed - speed, -c.maximumMotorForce, c.maximumMotorForce);
                    if (!a->isStatic) bodyA.velocity = bodyA.velocity - slideAxis * (impulse * invA);
                    if (!b->isStatic) bodyB.velocity = bodyB.velocity + slideAxis * (impulse * invB);
                }
            } else {
                linearError = delta * c.stiffness;
            }
            const Vec3 correction = linearError / invSum;
            if (!a->isStatic) a->transform.position = a->transform.position + correction * invA;
            if (!b->isStatic) b->transform.position = b->transform.position - correction * invB;
            const float relativeSpeed = dot(bodyB.velocity - bodyA.velocity, axis);
            const Vec3 damping = axis * (relativeSpeed * c.damping / invSum);
            if (!a->isStatic) bodyA.velocity = bodyA.velocity + damping * invA;
            if (!b->isStatic) bodyB.velocity = bodyB.velocity - damping * invB;

            if (c.type == ConstraintType::Fixed || c.type == ConstraintType::Hinge) {
                const Vec3 axisA = normalize(rotate(c.localAxisA, a->transform.rotation));
                const Vec3 axisB = normalize(rotate(c.localAxisB, b->transform.rotation));
                if (c.type == ConstraintType::Fixed) {
                    Vec3 error = (b->transform.rotation - a->transform.rotation) - c.referenceRotation;
                    for (int component=0; component<3; ++component) {
                        float* value = component==0 ? &error.x : component==1 ? &error.y : &error.z;
                        while (*value > 180.0f) *value -= 360.0f;
                        while (*value < -180.0f) *value += 360.0f;
                    }
                    const Vec3 angularCorrection = error * (c.stiffness / invSum);
                    if (!a->isStatic) a->transform.rotation = a->transform.rotation + angularCorrection * invA;
                    if (!b->isStatic) b->transform.rotation = b->transform.rotation - angularCorrection * invB;
                } else {
                    Vec3 hingeAxis = length(axisA) > 1.0e-5f ? axisA : Vec3(1,0,0);
                    const Vec3 misalignment = cross(axisA, axisB) * (57.2957795f * c.stiffness / invSum);
                    if (!a->isStatic) a->transform.rotation = a->transform.rotation + misalignment * invA;
                    if (!b->isStatic) b->transform.rotation = b->transform.rotation - misalignment * invB;
                    if (c.limitsEnabled) {
                        const Vec3 relative = b->transform.rotation - a->transform.rotation - c.referenceRotation;
                        const float angle = dot(relative, hingeAxis);
                        const float clamped = std::clamp(angle, c.minimumLimit, c.maximumLimit);
                        const Vec3 limitCorrection = hingeAxis * ((angle-clamped) * c.stiffness / invSum);
                        if (!a->isStatic) a->transform.rotation = a->transform.rotation + limitCorrection * invA;
                        if (!b->isStatic) b->transform.rotation = b->transform.rotation - limitCorrection * invB;
                    }
                    if (c.motorEnabled && c.maximumMotorForce > 0.0f) {
                        const float speed = dot(bodyB.angularVelocity - bodyA.angularVelocity, hingeAxis);
                        const float torque = std::clamp(c.motorSpeed-speed, -c.maximumMotorForce, c.maximumMotorForce);
                        if (!a->isStatic) bodyA.angularVelocity = bodyA.angularVelocity - hingeAxis * (torque * invA);
                        if (!b->isStatic) bodyB.angularVelocity = bodyB.angularVelocity + hingeAxis * (torque * invB);
                    }
                }
            }
        }
    }

    void solvePair(SceneObject& a, BodyState& bodyA,
                          SceneObject* b, BodyState* bodyB) {
        if (b != nullptr) {
            const physics::Contact hit = shapeContact(a, *b);
            resolveShapeContact(a, bodyA, b, bodyB, hit);
            return;
        }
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

    void stepFixed(Scene& scene, const MeshMap& customMeshes, float dt) {
        int requiredSubsteps = 1;
        for (const SceneObject& object : scene.getObjects()) {
            if (object.isStatic || !object.visible) continue;
            const auto body = bodies_.find(object.id);
            if (body == bodies_.end()) continue;
            const Collider collider = colliderFor(object.id);
            const Vec3 scale(std::fabs(object.transform.scale.x),
                             std::fabs(object.transform.scale.y),
                             std::fabs(object.transform.scale.z));
            float feature = collider.type == physics::ColliderType::Box
                    ? 0.5f * std::min(scale.x, std::min(scale.y, scale.z))
                    : collider.radius * std::min(scale.x, std::min(scale.y, scale.z));
            if (collider.type == physics::ColliderType::Capsule)
                feature = std::min(feature, collider.radius * std::min(scale.x, scale.z));
            feature = std::max(feature, 0.02f);
            const float travel = length(body->second.velocity) * dt +
                                 0.5f * GRAVITY * dt * dt;
            requiredSubsteps = std::max(requiredSubsteps,
                    static_cast<int>(std::ceil(travel / (feature * 0.4f))));
        }
        const int substeps = std::clamp(requiredSubsteps, 1, 32);
        const float substepDelta = dt / static_cast<float>(substeps);
        for (int i = 0; i < substeps; ++i)
            stepMicrostep(scene, customMeshes, substepDelta);
    }

    void stepMicrostep(Scene& scene, const MeshMap& customMeshes, float dt) {
        std::vector<SceneObject*> dynamicObjects;
        std::vector<SceneObject*> staticObjects;
        std::unordered_set<uint32_t> activeIds;
        std::unordered_map<uint32_t, Vec3> previousPositions;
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
                previousPositions[object.id] = object.transform.position;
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

        // Continuous collision detection: sweep a conservative bounding sphere
        // from the previous centre to the integrated centre and stop at the
        // earliest static AABB or triangle hit before discrete contact solving.
        for (SceneObject* dynamicObject : dynamicObjects) {
            const auto previous = previousPositions.find(dynamicObject->id);
            if (previous == previousPositions.end()) continue;
            BodyState& body = bodies_[dynamicObject->id];
            const Collider collider = colliderFor(dynamicObject->id);
            const Vec3 scale(std::fabs(dynamicObject->transform.scale.x),
                             std::fabs(dynamicObject->transform.scale.y),
                             std::fabs(dynamicObject->transform.scale.z));
            float radius = collider.radius * std::max(scale.x, std::max(scale.y, scale.z));
            if (collider.type == physics::ColliderType::Capsule)
                radius += collider.halfHeight * scale.y;
            else if (collider.type == physics::ColliderType::Box)
                radius = 0.5f * std::min(scale.x, std::min(scale.y, scale.z));
            radius = std::max(radius, 0.01f);
            const Vec3 end = dynamicObject->transform.position;
            physics::SweptHit earliest;
            for (SceneObject* obstacle : staticObjects) {
                const Collider obstacleCollider = colliderFor(obstacle->id);
                if (obstacleCollider.type == physics::ColliderType::TriangleMesh) {
                    const auto mesh = customMeshes.find(obstacle->id);
                    if (mesh == customMeshes.end()) continue;
                    const auto& bvh = triangleBvh(obstacle->id, mesh->second);
                    physics::Aabb localSweep;
                    localSweep.minimum = Vec3(std::numeric_limits<float>::max(),
                            std::numeric_limits<float>::max(), std::numeric_limits<float>::max());
                    localSweep.maximum = Vec3(-std::numeric_limits<float>::max(),
                            -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max());
                    const float meshScale = std::max(0.001f, std::min(
                            std::fabs(obstacle->transform.scale.x),
                            std::min(std::fabs(obstacle->transform.scale.y),
                                     std::fabs(obstacle->transform.scale.z))));
                    const float localRadius = radius / meshScale;
                    for (int endpoint = 0; endpoint < 2; ++endpoint) {
                        const Vec3 world = endpoint == 0 ? previous->second : end;
                        const Vec3 local = meshLocalPoint(*obstacle, world);
                        localSweep.minimum.x = std::min(localSweep.minimum.x, local.x - localRadius);
                        localSweep.minimum.y = std::min(localSweep.minimum.y, local.y - localRadius);
                        localSweep.minimum.z = std::min(localSweep.minimum.z, local.z - localRadius);
                        localSweep.maximum.x = std::max(localSweep.maximum.x, local.x + localRadius);
                        localSweep.maximum.y = std::max(localSweep.maximum.y, local.y + localRadius);
                        localSweep.maximum.z = std::max(localSweep.maximum.z, local.z + localRadius);
                    }
                    std::vector<uint32_t> candidates;
                    bvh.query(localSweep, candidates);
                    const auto& vertices = mesh->second.getVertices();
                    const auto& indices = mesh->second.getIndices();
                    for (uint32_t offset : candidates) {
                        if (static_cast<size_t>(offset) + 2 >= indices.size()) continue;
                        const uint32_t ia = indices[offset], ib = indices[offset + 1],
                                       ic = indices[offset + 2];
                        if (ia >= vertices.size() || ib >= vertices.size() || ic >= vertices.size()) continue;
                        const physics::Triangle triangle{
                            meshWorldPoint(*obstacle, vertices[ia].position),
                            meshWorldPoint(*obstacle, vertices[ib].position),
                            meshWorldPoint(*obstacle, vertices[ic].position)};
                        const auto hit = physics::sweptSphereTriangle(
                                physics::Sphere{previous->second, radius}, end, triangle);
                        if (hit.hit && (!earliest.hit || hit.time < earliest.time))
                            earliest = hit;
                    }
                } else if (collider.type == physics::ColliderType::Box) {
                    const physics::Aabb movingBounds =
                            collisionBounds(worldBounds(*dynamicObject));
                    const physics::Aabb obstacleBounds =
                            collisionBounds(worldBounds(*obstacle));
                    const Vec3 halfMoving = (movingBounds.maximum-movingBounds.minimum)*0.5f;
                    const Vec3 halfObstacle = (obstacleBounds.maximum-obstacleBounds.minimum)*0.5f;
                    const Vec3 obstacleCenter = (obstacleBounds.maximum+obstacleBounds.minimum)*0.5f;
                    const auto hit = physics::sweptAabbAabb(
                            previous->second, end, halfMoving,
                            obstacleCenter, obstacleCenter, halfObstacle);
                    if (hit.hit && (!earliest.hit || hit.time < earliest.time))
                        earliest = hit;
                } else {
                    const auto hit = physics::sweptSphereAabb(
                            physics::Sphere{previous->second, radius}, end,
                            collisionBounds(worldBounds(*obstacle)));
                    if (hit.hit && (!earliest.hit || hit.time < earliest.time))
                        earliest = hit;
                }
            }
            if (earliest.hit) {
                dynamicObject->transform.position = previous->second +
                        (end - previous->second) * std::max(0.0f, earliest.time - 0.00001f);
                const float normalSpeed = dot(body.velocity, earliest.normal);
                if (normalSpeed < 0.0f)
                    body.velocity = body.velocity - earliest.normal *
                            ((1.0f + body.restitution) * normalSpeed);
            }
        }

        // Swept dynamic-vs-dynamic sphere proxies prevent two fast bodies
        // crossing one another between discrete broadphase samples.
        for (size_t i = 0; i < dynamicObjects.size(); ++i) {
            SceneObject& a = *dynamicObjects[i];
            const auto previousA = previousPositions.find(a.id);
            if (previousA == previousPositions.end()) continue;
            const Collider colliderA = colliderFor(a.id);
            const Vec3 scaleA(std::fabs(a.transform.scale.x),
                              std::fabs(a.transform.scale.y),
                              std::fabs(a.transform.scale.z));
            float radiusA = colliderA.radius * std::max(scaleA.x, std::max(scaleA.y, scaleA.z));
            if (colliderA.type == physics::ColliderType::Capsule)
                radiusA += colliderA.halfHeight * scaleA.y;
            else if (colliderA.type == physics::ColliderType::Box)
                radiusA = 0.5f * std::min(scaleA.x, std::min(scaleA.y, scaleA.z));
            radiusA = std::max(radiusA, 0.01f);
            for (size_t j = i + 1; j < dynamicObjects.size(); ++j) {
                SceneObject& b = *dynamicObjects[j];
                const auto previousB = previousPositions.find(b.id);
                if (previousB == previousPositions.end()) continue;
                const Collider colliderB = colliderFor(b.id);
                const Vec3 scaleB(std::fabs(b.transform.scale.x),
                                  std::fabs(b.transform.scale.y),
                                  std::fabs(b.transform.scale.z));
                float radiusB = colliderB.radius * std::max(scaleB.x, std::max(scaleB.y, scaleB.z));
                if (colliderB.type == physics::ColliderType::Capsule)
                    radiusB += colliderB.halfHeight * scaleB.y;
                else if (colliderB.type == physics::ColliderType::Box)
                    radiusB = 0.5f * std::min(scaleB.x, std::min(scaleB.y, scaleB.z));
                radiusB = std::max(radiusB, 0.01f);
                physics::SweptHit hit;
                if (colliderA.type == physics::ColliderType::Box &&
                    colliderB.type == physics::ColliderType::Box) {
                    const physics::Aabb boundsA = collisionBounds(worldBounds(a));
                    const physics::Aabb boundsB = collisionBounds(worldBounds(b));
                    const Vec3 halfA = (boundsA.maximum-boundsA.minimum)*0.5f;
                    const Vec3 halfB = (boundsB.maximum-boundsB.minimum)*0.5f;
                    hit = physics::sweptAabbAabb(previousA->second, a.transform.position, halfA,
                            previousB->second, b.transform.position, halfB);
                } else {
                    hit = physics::sweptSphereSphere(
                            physics::Sphere{previousA->second, radiusA}, a.transform.position,
                            physics::Sphere{previousB->second, radiusB}, b.transform.position);
                }
                if (!hit.hit) continue;
                const Vec3 endA = a.transform.position;
                const Vec3 endB = b.transform.position;
                const float time = std::max(0.0f, hit.time - 0.00001f);
                a.transform.position = previousA->second + (endA-previousA->second)*time;
                b.transform.position = previousB->second + (endB-previousB->second)*time;
                BodyState& bodyA = bodies_[a.id];
                BodyState& bodyB = bodies_[b.id];
                const float invA = 1.0f / bodyA.mass;
                const float invB = 1.0f / bodyB.mass;
                const float invSum = invA + invB;
                const float normalSpeed = dot(bodyA.velocity-bodyB.velocity, hit.normal);
                if (normalSpeed < 0.0f && invSum > 0.0f) {
                    const float restitution = std::min(bodyA.restitution, bodyB.restitution);
                    const float impulseMagnitude = -(1.0f+restitution)*normalSpeed/invSum;
                    const Vec3 impulse = hit.normal * impulseMagnitude;
                    bodyA.velocity = bodyA.velocity + impulse*invA;
                    bodyB.velocity = bodyB.velocity - impulse*invB;
                }
                const float separation = 0.001f;
                a.transform.position = a.transform.position - hit.normal*(separation*invA/invSum);
                b.transform.position = b.transform.position + hit.normal*(separation*invB/invSum);
            }
        }
        for (int iteration = 0; iteration < SOLVER_ITERATIONS; ++iteration) {
            for (SceneObject* dynamicObject : dynamicObjects) {
                BodyState& body = bodies_[dynamicObject->id];
                for (SceneObject* staticObject : staticObjects) {
                    const Collider staticCollider = colliderFor(staticObject->id);
                    if (staticCollider.type == physics::ColliderType::TriangleMesh) {
                        const auto mesh = customMeshes.find(staticObject->id);
                        if (mesh != customMeshes.end()) {
                            const auto& bvh = triangleBvh(staticObject->id, mesh->second);
                            solveMeshCollision(*dynamicObject, body, *staticObject,
                                               mesh->second, bvh);
                        }
                    } else if (physics::overlapsAabb(
                            collisionBounds(worldBounds(*dynamicObject)),
                            collisionBounds(worldBounds(*staticObject)))) {
                        solvePair(*dynamicObject, body, staticObject, nullptr);
                    }
                }
            }
            std::vector<physics::Aabb> dynamicBounds;
            dynamicBounds.reserve(dynamicObjects.size());
            for (SceneObject* object : dynamicObjects)
                dynamicBounds.push_back(collisionBounds(worldBounds(*object)));
            const auto candidatePairs = physics::sweepAndPrune(dynamicBounds);
            for (const auto& pair : candidatePairs) {
                SceneObject& a = *dynamicObjects[pair.first];
                SceneObject& b = *dynamicObjects[pair.second];
                solvePair(a, bodies_[a.id], &b, &bodies_[b.id]);
            }
            solveDistanceConstraints(scene);
        }
    }
};

} // namespace nova
