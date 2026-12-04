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

    const auto bounds = RigidBodyWorld::worldBounds(*box);
    assert(bounds.maximum.y > bounds.minimum.y);
    assert(!physics.setBodyProperties(boxId, -1.0f, 0.2f, 0.4f));

    physics.reset();
    assert(physics.bodyState(boxId) == nullptr);
    return 0;
}
