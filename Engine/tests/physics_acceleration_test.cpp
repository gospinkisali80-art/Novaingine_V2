#include <cassert>
#include <vector>
#include "../src/Physics/PhysicsAcceleration.h"

int main() {
    using namespace nova;
    using namespace nova::physics;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    for (int triangle = 0; triangle < 8; ++triangle) {
        const float baseX = triangle < 4
                ? -1.0f + static_cast<float>(triangle) * 0.35f
                : 10.0f + static_cast<float>(triangle - 4) * 0.35f;
        const uint32_t first = static_cast<uint32_t>(vertices.size());
        vertices.emplace_back(Vec3(baseX,0,-0.5f),Vec3(0,1,0),0,0);
        vertices.emplace_back(Vec3(baseX+0.2f,0,-0.5f),Vec3(0,1,0),1,0);
        vertices.emplace_back(Vec3(baseX+0.1f,0,0.5f),Vec3(0,1,0),0.5f,1);
        indices.push_back(first);
        indices.push_back(first+1);
        indices.push_back(first+2);
    }
    Mesh mesh(vertices,indices);
    StaticTriangleBvh bvh;
    bvh.build(mesh);
    assert(bvh.triangleCount()==8);
    std::vector<uint32_t> candidates;
    bvh.query(Aabb{Vec3(-2,-1,-2),Vec3(2,1,2)},candidates);
    assert(candidates.size()==4);
    for (uint32_t offset : candidates) assert(offset < 12);
    bvh.query(Aabb{Vec3(9,-1,-2),Vec3(13,1,2)},candidates);
    assert(candidates.size()==4);
    for (uint32_t offset : candidates) assert(offset >= 12);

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
