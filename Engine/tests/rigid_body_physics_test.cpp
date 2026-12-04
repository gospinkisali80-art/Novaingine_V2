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


    // Ball-socket anchors stay coincident while both bodies are dynamic.
    Scene ballSocketScene;
    Transform ballLeft, ballRight;
    ballLeft.position = Vec3(-1, 4, 0);
    ballRight.position = Vec3(1, 4, 0);
    const uint32_t ballA = ballSocketScene.addObject("Ball A", PrimitiveType::Cube, ballLeft, Color());
    const uint32_t ballB = ballSocketScene.addObject("Ball B", PrimitiveType::Cube, ballRight, Color());
    ballSocketScene.find(ballA)->isStatic = false;
    ballSocketScene.find(ballB)->isStatic = false;
    RigidBodyWorld ballWorld;
    RigidBodyWorld::DistanceConstraint ball;
    ball.bodyA = ballA; ball.bodyB = ballB;
    ball.type = RigidBodyWorld::ConstraintType::BallSocket;
    ball.stiffness = 1.0f; ball.damping = 0.0f;
    assert(ballWorld.addDistanceConstraint(ball));
    for (int i = 0; i < 3; ++i) ballWorld.step(ballSocketScene, 1.0f/60.0f);
    const Vec3 anchorDelta = ballSocketScene.find(ballB)->transform.position -
                             ballSocketScene.find(ballA)->transform.position;
    assert(length(anchorDelta) < 0.2f);

    // Spring constraints restore toward a configured rest length rather than
    // hard-locking the connected pair.
    Scene springScene;
    Transform springA, springB;
    springA.position = Vec3(-1, 5, 0);
    springB.position = Vec3(2, 5, 0);
    const uint32_t springIdA = springScene.addObject("Spring A", PrimitiveType::Cube, springA, Color());
    const uint32_t springIdB = springScene.addObject("Spring B", PrimitiveType::Cube, springB, Color());
    springScene.find(springIdA)->isStatic = false;
    springScene.find(springIdB)->isStatic = false;
    RigidBodyWorld springWorld;
    RigidBodyWorld::DistanceConstraint spring;
    spring.bodyA = springIdA; spring.bodyB = springIdB;
    spring.type = RigidBodyWorld::ConstraintType::Spring;
    spring.restLength = 1.0f; spring.stiffness = 1.0f; spring.damping = 0.0f;
    assert(springWorld.addDistanceConstraint(spring));
    for (int i = 0; i < 4; ++i) springWorld.step(springScene, 1.0f/60.0f);
    const float springLength = length(springScene.find(springIdB)->transform.position -
                                      springScene.find(springIdA)->transform.position);
    assert(springLength < 3.0f);


    // Two fast moving spheres sweep through the same point in one 1/60 s
    // interval. Continuous dynamic-pair collision must stop them meeting
    // at the same location and apply an opposing normal impulse.
    Scene fastPairScene;
    Transform fastLeft, fastRight;
    fastLeft.position = Vec3(-2.0f, 8.0f, 0.0f);
    fastRight.position = Vec3(2.0f, 8.0f, 0.0f);
    const uint32_t fastA = fastPairScene.addObject(
            "Fast A", PrimitiveType::Sphere, fastLeft, Color());
    const uint32_t fastB = fastPairScene.addObject(
            "Fast B", PrimitiveType::Sphere, fastRight, Color());
    fastPairScene.find(fastA)->isStatic = false;
    fastPairScene.find(fastB)->isStatic = false;
    RigidBodyWorld fastWorld;
    assert(fastWorld.setCollider(fastA, physics::ColliderType::Sphere, 0.5f));
    assert(fastWorld.setCollider(fastB, physics::ColliderType::Sphere, 0.5f));
    assert(fastWorld.setVelocity(fastA, Vec3(240.0f, 0.0f, 0.0f)));
    assert(fastWorld.setVelocity(fastB, Vec3(-240.0f, 0.0f, 0.0f)));
    fastWorld.step(fastPairScene, 1.0f / 60.0f);
    const Vec3 fastSeparation = fastPairScene.find(fastB)->transform.position -
                                fastPairScene.find(fastA)->transform.position;
    assert(length(fastSeparation) >= 0.95f);
    assert(fastWorld.bodyState(fastA)->velocity.x < 1.0f);
    assert(fastWorld.bodyState(fastB)->velocity.x > -1.0f);

    physics.reset();
    assert(physics.bodyState(boxId) == nullptr);
    return 0;
}
