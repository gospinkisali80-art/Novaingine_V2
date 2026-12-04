#include <cassert>
#include <cmath>

#include "../src/Physics/RigidBodyWorld.h"

static bool near(float a, float b, float epsilon = 0.04f) {
    return std::fabs(a - b) <= epsilon;
}

int main() {
    using namespace nova;

    Scene scene;
    Transform floorTransform;
    floorTransform.position = Vec3(0.0f, -0.5f, 0.0f);
    floorTransform.scale = Vec3(20.0f, 1.0f, 20.0f);
    const uint32_t floorId = scene.addObject(
        "Physics Floor", PrimitiveType::Cube, floorTransform, Color(0.4f, 0.4f, 0.4f));
    assert(floorId != 0);

    Transform boxTransform;
    boxTransform.position = Vec3(0.0f, 4.0f, 0.0f);
    const uint32_t boxId = scene.addObject(
        "Falling Box", PrimitiveType::Cube, boxTransform, Color(0.8f, 0.2f, 0.2f));
    SceneObject* box = scene.find(boxId);
    assert(box != nullptr);
    box->isStatic = false;

    RigidBodyWorld physics;
    assert(physics.setBodyProperties(boxId, 1.0f, 0.05f, 0.8f));
    for (int frame = 0; frame < 180; ++frame)
        physics.step(scene, 1.0f / 60.0f);

    box = scene.find(boxId);
    assert(box != nullptr);
    assert(near(box->transform.position.y, 0.5f));
    const RigidBodyWorld::BodyState* body = physics.bodyState(boxId);
    assert(body != nullptr);
    assert(std::fabs(body->velocity.y) < 0.05f);

    const float oldX = box->transform.position.x;
    assert(physics.applyImpulse(boxId, Vec3(2.0f, 0.0f, 0.0f)));
    physics.step(scene, 1.0f / 60.0f);
    assert(box->transform.position.x > oldX);

    assert(physics.setCollider(boxId, nova::physics::ColliderType::Sphere, 0.45f));
    assert(!physics.setCollider(boxId, nova::physics::ColliderType::Capsule, -0.1f, 0.8f));
    assert(physics.setAngularVelocity(boxId, Vec3(0.0f, 1.0f, 0.0f)));
    const float oldRotationY = box->transform.rotation.y;
    physics.step(scene, 1.0f / 60.0f);
    assert(box->transform.rotation.y > oldRotationY);

    Scene constraintScene;
    Transform left;
    Transform right;
    left.position = Vec3(-1.5f, 5.0f, 0.0f);
    right.position = Vec3(1.5f, 5.0f, 0.0f);
    const uint32_t leftId = constraintScene.addObject("Anchor A", PrimitiveType::Cube, left, Color());
    const uint32_t rightId = constraintScene.addObject("Anchor B", PrimitiveType::Cube, right, Color());
    constraintScene.find(leftId)->isStatic = false;
    constraintScene.find(rightId)->isStatic = false;
    RigidBodyWorld constrained;
    RigidBodyWorld::DistanceConstraint link;
    link.bodyA = leftId;
    link.bodyB = rightId;
    link.restLength = 2.0f;
    link.stiffness = 1.0f;
    link.damping = 0.5f;
    assert(constrained.addDistanceConstraint(link));
    assert(constrained.setVelocity(rightId, Vec3(4.0f, 0.0f, 0.0f)));
    for (int frame = 0; frame < 4; ++frame)
        constrained.step(constraintScene, 1.0f / 60.0f);
    const Vec3 separation = constraintScene.find(rightId)->transform.position -
                            constraintScene.find(leftId)->transform.position;
    assert(length(separation) < 2.2f);
    constrained.clearConstraints();

    // A dynamic sphere must collide with the actual triangles of a static
    // imported-mesh collider, not only with its bounding box.
    Scene meshScene;
    Transform meshTransform;
    const uint32_t meshId = meshScene.addObject(
            "Imported Collision Mesh", PrimitiveType::Cube, meshTransform, Color());
    std::vector<Vertex> floorVertices{
        Vertex(Vec3(-5.0f, 0.0f, -5.0f), Vec3(0, 1, 0), 0, 0),
        Vertex(Vec3(5.0f, 0.0f, -5.0f), Vec3(0, 1, 0), 1, 0),
        Vertex(Vec3(0.0f, 0.0f, 5.0f), Vec3(0, 1, 0), 0.5f, 1)
    };
    Mesh triangleFloor(std::move(floorVertices), {0, 1, 2});
    RigidBodyWorld::MeshMap collisionMeshes;
    collisionMeshes.emplace(meshId, triangleFloor);
    Transform sphereTransform;
    sphereTransform.position = Vec3(0.0f, 2.0f, 0.0f);
    const uint32_t sphereId = meshScene.addObject(
            "Mesh Test Sphere", PrimitiveType::Sphere, sphereTransform, Color());
    meshScene.find(sphereId)->isStatic = false;
    RigidBodyWorld meshPhysics;
    assert(meshPhysics.setCollider(meshId, nova::physics::ColliderType::TriangleMesh));
    assert(meshPhysics.setCollider(sphereId, nova::physics::ColliderType::Sphere, 0.5f));
    for (int frame = 0; frame < 150; ++frame)
        meshPhysics.step(meshScene, collisionMeshes, 1.0f / 60.0f);
    assert(near(meshScene.find(sphereId)->transform.position.y, 0.5f, 0.08f));

    const auto bounds = RigidBodyWorld::worldBounds(*box);
    assert(bounds.maximum.y > bounds.minimum.y);
    assert(!physics.setBodyProperties(boxId, -1.0f, 0.2f, 0.4f));

    physics.reset();
    assert(physics.bodyState(boxId) == nullptr);
    return 0;
}
