#include <cassert>
#include <cmath>

#include "../src/Physics/PhysicsCollision.h"

static bool near(float a, float b, float epsilon = 0.02f) {
    return std::fabs(a - b) <= epsilon;
}

int main() {
    using namespace nova;
    using namespace nova::physics;

    const Contact sphereHit = sphereSphere(
            Sphere{Vec3(0, 0, 0), 1.0f},
            Sphere{Vec3(1.5f, 0, 0), 1.0f});
    assert(sphereHit.hit);
    assert(near(sphereHit.penetration, 0.5f));
    assert(sphereHit.normal.x < -0.99f);

    const Contact sphereMiss = sphereSphere(
            Sphere{Vec3(0, 0, 0), 0.5f},
            Sphere{Vec3(2, 0, 0), 0.5f});
    assert(!sphereMiss.hit);

    const Aabb box{Vec3(-1, -1, -1), Vec3(1, 1, 1)};
    const Contact sphereBox = sphereAabb(Sphere{Vec3(1.25f, 0, 0), 0.5f}, box);
    assert(sphereBox.hit);
    assert(near(sphereBox.penetration, 0.25f));
    assert(sphereBox.normal.x > 0.99f);

    const Contact capsuleBox = capsuleAabb(
            Capsule{Vec3(1.25f, -0.5f, 0), Vec3(1.25f, 0.5f, 0), 0.5f}, box);
    assert(capsuleBox.hit);
    assert(capsuleBox.penetration > 0.0f);

    const Triangle floor{Vec3(-2, 0, -2), Vec3(2, 0, -2), Vec3(0, 0, 2)};
    const Contact sphereMesh = sphereTriangle(Sphere{Vec3(0, 0.25f, 0), 0.5f}, floor);
    assert(sphereMesh.hit);
    assert(near(sphereMesh.penetration, 0.25f));
    assert(sphereMesh.normal.y > 0.99f);

    const Contact capsuleMesh = capsuleTriangle(
            Capsule{Vec3(0, 0.2f, -0.2f), Vec3(0, 0.8f, -0.2f), 0.3f}, floor);
    assert(capsuleMesh.hit);

    const Vec3 closest = closestPointOnTriangle(Vec3(0, 2, 0), floor);
    assert(near(closest.y, 0.0f));
    assert(validRadius(0.25f));
    assert(!validRadius(-1.0f));

    const physics::SweptHit wallHit = physics::sweptSphereAabb(
        physics::Sphere{Vec3(-4,0,0),0.5f},Vec3(4,0,0),
        physics::Aabb{Vec3(-0.1f,-2,-2),Vec3(0.1f,2,2)});
    assert(wallHit.hit && wallHit.time>0.0f && wallHit.time<1.0f);
    assert(wallHit.normal.x < -0.9f);
    const physics::SweptHit triangleHit = physics::sweptSphereTriangle(
        physics::Sphere{Vec3(0,2,0),0.25f},Vec3(0,-2,0),
        physics::Triangle{Vec3(-1,0,-1),Vec3(1,0,-1),Vec3(0,0,1)});
    assert(triangleHit.hit && triangleHit.time>0.0f && triangleHit.time<1.0f);
    assert(triangleHit.normal.y > 0.9f);
    const physics::SweptHit sweptSphereHit = physics::sweptSphereSphere(
        physics::Sphere{Vec3(-3,0,0),0.5f},Vec3(3,0,0),
        physics::Sphere{Vec3(0,0,0),0.5f},Vec3(0,0,0));
    assert(sweptSphereHit.hit && sweptSphereHit.time>0.0f && sweptSphereHit.time<1.0f);


    const physics::SweptHit boxPairHit = physics::sweptAabbAabb(
        Vec3(-4,0,0), Vec3(4,0,0), Vec3(0.5f,0.5f,0.5f),
        Vec3(4,0,0), Vec3(-4,0,0), Vec3(0.5f,0.5f,0.5f));
    assert(boxPairHit.hit && boxPairHit.time > 0.0f && boxPairHit.time < 1.0f);
    assert(boxPairHit.normal.x < -0.9f);

    return 0;
}
