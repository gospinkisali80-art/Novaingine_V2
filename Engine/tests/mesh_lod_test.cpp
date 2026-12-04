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
    return 0;
}
