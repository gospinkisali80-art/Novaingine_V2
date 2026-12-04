#include <cassert>
#include <cmath>
#include "../src/Geometry/GltfNodeTransform.h"

static bool near(float a,float b,float epsilon=1.0e-4f) {
    return std::fabs(a-b)<=epsilon;
}

int main() {
    float identity[16]={
        1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1
    };
    nova::Vec3 p=nova::gltf::NodeTransform::position(identity,nova::Vec3(1,2,3));
    assert(near(p.x,1)&&near(p.y,2)&&near(p.z,3));

    float translatedScaled[16]={
        2,0,0,0, 0,3,0,0, 0,0,4,0, 5,-2,7,1
    };
    p=nova::gltf::NodeTransform::position(translatedScaled,nova::Vec3(1,2,3));
    assert(near(p.x,7)&&near(p.y,4)&&near(p.z,19));

    nova::Vec3 n=nova::gltf::NodeTransform::normal(
        translatedScaled,nova::Vec3(1,1,1));
    nova::Vec3 expected=nova::normalize(nova::Vec3(.5f,1.0f/3.0f,.25f));
    assert(near(n.x,expected.x)&&near(n.y,expected.y)&&near(n.z,expected.z));

    float mirrored[16]={
        -1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1
    };
    assert(nova::gltf::NodeTransform::reversesWinding(mirrored));
    assert(!nova::gltf::NodeTransform::reversesWinding(identity));

    float rotated[16]={
        0,1,0,0, -1,0,0,0, 0,0,1,0, 0,0,0,1
    };
    p=nova::gltf::NodeTransform::position(rotated,nova::Vec3(1,0,0));
    assert(near(p.x,0)&&near(p.y,1)&&near(p.z,0));
    n=nova::gltf::NodeTransform::normal(rotated,nova::Vec3(1,0,0));
    assert(near(n.x,0)&&near(n.y,1)&&near(n.z,0));
    return 0;
}
