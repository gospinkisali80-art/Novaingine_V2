#include <cassert>
#include <vector>
#include "../src/Physics/PhysicsAcceleration.h"

int main() {
    using namespace nova;
    using namespace nova::physics;
    std::vector<Vertex> vertices{
        Vertex(Vec3(-1,0,-1),Vec3(0,1,0),0,0),
        Vertex(Vec3(1,0,-1),Vec3(0,1,0),1,0),
        Vertex(Vec3(0,0,1),Vec3(0,1,0),0.5f,1),
        Vertex(Vec3(10,0,10),Vec3(0,1,0),0,0),
        Vertex(Vec3(12,0,10),Vec3(0,1,0),1,0),
        Vertex(Vec3(11,0,12),Vec3(0,1,0),0.5f,1)
    };
    Mesh mesh(vertices,{0,1,2,3,4,5});
    StaticTriangleBvh bvh;
    bvh.build(mesh);
    assert(bvh.triangleCount()==2);
    std::vector<uint32_t> candidates;
    bvh.query(Aabb{Vec3(-2,-1,-2),Vec3(2,1,2)},candidates);
    assert(candidates.size()==1 && candidates[0]==0);
    bvh.query(Aabb{Vec3(9,-1,9),Vec3(13,1,13)},candidates);
    assert(candidates.size()==1 && candidates[0]==3);

    std::vector<Aabb> bounds{
        {Vec3(0,0,0),Vec3(1,1,1)},
        {Vec3(0.5f,0.5f,0.5f),Vec3(1.5f,1.5f,1.5f)},
        {Vec3(4,4,4),Vec3(5,5,5)},
        {Vec3(0,4,0),Vec3(1,5,1)}
    };
    const auto pairs=sweepAndPrune(bounds);
    assert(pairs.size()==1);
    assert(pairs[0].first==0 && pairs[0].second==1);
    return 0;
}
