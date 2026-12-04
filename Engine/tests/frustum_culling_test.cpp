#include <cassert>

#include "../src/Renderer/FrustumCulling.h"

int main() {
    using namespace nova;
    using namespace nova::rendering;

    Mat4 identity;
    const Frustum frustum = Frustum::fromViewProjection(identity);
    assert(frustum.valid);

    const Bounds3 inside{Vec3(-0.5f, -0.5f, -0.5f),
                         Vec3(0.5f, 0.5f, 0.5f)};
    const Bounds3 outsideRight{Vec3(2.0f, -0.25f, -0.25f),
                               Vec3(3.0f, 0.25f, 0.25f)};
    const Bounds3 outsideNear{Vec3(-0.25f, -0.25f, -3.0f),
                              Vec3(0.25f, 0.25f, -2.0f)};
    assert(frustum.intersects(inside));
    assert(!frustum.intersects(outsideRight));
    assert(!frustum.intersects(outsideNear));

    Transform transform;
    transform.position = Vec3(4.0f, 0.0f, 0.0f);
    transform.scale = Vec3(2.0f, 1.0f, 1.0f);
    const Bounds3 world = transformBounds(inside, transform);
    assert(world.minimum.x < 3.1f);
    assert(world.maximum.x > 4.9f);
    assert(world.minimum.y < -0.49f && world.maximum.y > 0.49f);
    return 0;
}
