#include <cassert>

#include "../src/Renderer/MeshLodGenerator.h"

int main() {
    using namespace nova;

    Mesh grid;
    const int divisions = 24;
    grid.reserve(static_cast<size_t>((divisions + 1) * (divisions + 1)),
                 static_cast<size_t>(divisions * divisions * 6));
    for (int z = 0; z <= divisions; ++z) {
        for (int x = 0; x <= divisions; ++x) {
            const float u = static_cast<float>(x) / divisions;
            const float v = static_cast<float>(z) / divisions;
            grid.addVertex(Vertex(Vec3(u * 4.0f, 0.0f, v * 4.0f),
                                  Vec3(0.0f, 1.0f, 0.0f), u, v));
        }
    }
    for (int z = 0; z < divisions; ++z) {
        for (int x = 0; x < divisions; ++x) {
            const uint32_t a = static_cast<uint32_t>(z * (divisions + 1) + x);
            const uint32_t b = a + 1;
            const uint32_t c = a + static_cast<uint32_t>(divisions + 1);
            const uint32_t d = c + 1;
            grid.addTriangle(a, c, b);
            grid.addTriangle(b, c, d);
        }
    }
    assert(grid.isValid());

    const Mesh lod = rendering::generateVertexClusterLod(grid, 0.30f);
    assert(lod.isValid());
    assert(lod.vertexCount() < grid.vertexCount());
    assert(lod.triangleCount() < grid.triangleCount());
    assert(lod.getBounds().valid);

    // Index-only animated LOD must preserve source vertex indices and TEXCOORD_1.
    Mesh uvMesh;
    uvMesh.setData({
        Vertex(Vec3(0,0,0),Vec3(0,0,1),0,0,0.1f,0.2f),
        Vertex(Vec3(1,0,0),Vec3(0,0,1),1,0,0.8f,0.2f),
        Vertex(Vec3(0,1,0),Vec3(0,0,1),0,1,0.1f,0.9f),
        Vertex(Vec3(1,1,0),Vec3(0,0,1),1,1,0.8f,0.9f)
    },{0,1,2,1,3,2});
    const auto subset = nova::rendering::generateTriangleSubsetIndices(uvMesh,2);
    assert(subset.size()==3);
    for (uint32_t index : subset) assert(index < uvMesh.vertexCount());
    assert(std::fabs(uvMesh.getVertices()[1].u1-0.8f)<1e-6f);

    return 0;
}
