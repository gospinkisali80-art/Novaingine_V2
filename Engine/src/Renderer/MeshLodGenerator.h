#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "../Geometry/Mesh.h"

namespace nova {
namespace rendering {

struct QuantizedVertexKey {
    int64_t x = 0;
    int64_t y = 0;
    int64_t z = 0;
    int64_t u = 0;
    int64_t v = 0;
    int64_t u1 = 0;
    int64_t v1 = 0;
    int64_t nx = 0;
    int64_t ny = 0;
    int64_t nz = 0;

    bool operator==(const QuantizedVertexKey& other) const {
        return x == other.x && y == other.y && z == other.z &&
               u == other.u && v == other.v && u1 == other.u1 &&
               v1 == other.v1 && nx == other.nx && ny == other.ny &&
               nz == other.nz;
    }
};

struct QuantizedVertexHash {
    size_t operator()(const QuantizedVertexKey& key) const {
        size_t value = std::hash<int64_t>{}(key.x);
        auto combine = [&value](int64_t part) {
            const size_t hashed = std::hash<int64_t>{}(part);
            value ^= hashed + 0x9e3779b9u + (value << 6u) + (value >> 2u);
        };
        combine(key.y);
        combine(key.z);
        combine(key.u);
        combine(key.v);
        combine(key.u1);
        combine(key.v1);
        combine(key.nx);
        combine(key.ny);
        combine(key.nz);
        return value;
    }
};

inline Mesh generateVertexClusterLod(const Mesh& source, float cellSize,
                                     std::vector<uint32_t>* sourceToCluster = nullptr,
                                     std::vector<uint32_t>* clusterCounts = nullptr) {
    if (!source.isValid() || !std::isfinite(cellSize) || cellSize <= 1.0e-6f)
        return Mesh{};

    struct Accumulator {
        Vec3 position;
        Vec3 normal;
        float u = 0.0f;
        float v = 0.0f;
        float u1 = 0.0f;
        float v1 = 0.0f;
        uint32_t count = 0;
    };

    const auto& vertices = source.getVertices();
    const auto& indices = source.getIndices();
    std::unordered_map<QuantizedVertexKey, uint32_t, QuantizedVertexHash> clusters;
    std::vector<Accumulator> accumulated;
    std::vector<uint32_t> remap(vertices.size(), 0);
    clusters.reserve(vertices.size());
    accumulated.reserve(vertices.size());

    const float uvCell = 0.05f;
    const float normalCell = 0.125f;
    for (size_t i = 0; i < vertices.size(); ++i) {
        const Vertex& vertex = vertices[i];
        const QuantizedVertexKey key{
            static_cast<int64_t>(std::llround(vertex.position.x / cellSize)),
            static_cast<int64_t>(std::llround(vertex.position.y / cellSize)),
            static_cast<int64_t>(std::llround(vertex.position.z / cellSize)),
            static_cast<int64_t>(std::llround(vertex.u / uvCell)),
            static_cast<int64_t>(std::llround(vertex.v / uvCell)),
            static_cast<int64_t>(std::llround(vertex.u1 / uvCell)),
            static_cast<int64_t>(std::llround(vertex.v1 / uvCell)),
            static_cast<int64_t>(std::llround(vertex.normal.x / normalCell)),
            static_cast<int64_t>(std::llround(vertex.normal.y / normalCell)),
            static_cast<int64_t>(std::llround(vertex.normal.z / normalCell))};
        auto found = clusters.find(key);
        uint32_t destination = 0;
        if (found == clusters.end()) {
            destination = static_cast<uint32_t>(accumulated.size());
            clusters.emplace(key, destination);
            accumulated.push_back(Accumulator{});
        } else {
            destination = found->second;
        }
        Accumulator& output = accumulated[destination];
        output.position = output.position + vertex.position;
        output.normal = output.normal + vertex.normal;
        output.u += vertex.u;
        output.v += vertex.v;
        output.u1 += vertex.u1;
        output.v1 += vertex.v1;
        ++output.count;
        remap[i] = destination;
    }

    std::vector<Vertex> outputVertices;
    outputVertices.reserve(accumulated.size());
    for (const Accumulator& item : accumulated) {
        const float inverseCount = item.count > 0
                ? 1.0f / static_cast<float>(item.count) : 1.0f;
        Vec3 normal = normalize(item.normal);
        if (length(normal) < 1.0e-6f) normal = Vec3(0, 1, 0);
        outputVertices.emplace_back(item.position * inverseCount, normal,
                item.u * inverseCount, item.v * inverseCount,
                item.u1 * inverseCount, item.v1 * inverseCount);
    }

    std::vector<uint32_t> outputIndices;
    outputIndices.reserve(indices.size());
    std::unordered_map<uint64_t, bool> triangleSet;
    triangleSet.reserve(indices.size() / 3);
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        const uint32_t a = remap[indices[i]];
        const uint32_t b = remap[indices[i + 1]];
        const uint32_t c = remap[indices[i + 2]];
        if (a == b || b == c || c == a) continue;
        uint32_t sorted[3] = {a, b, c};
        std::sort(sorted, sorted + 3);
        const uint64_t key = (static_cast<uint64_t>(sorted[0]) << 42u) ^
                             (static_cast<uint64_t>(sorted[1]) << 21u) ^
                             static_cast<uint64_t>(sorted[2]);
        if (triangleSet.find(key) != triangleSet.end()) continue;
        triangleSet.emplace(key, true);
        outputIndices.push_back(a);
        outputIndices.push_back(b);
        outputIndices.push_back(c);
    }

    Mesh result;
    result.setData(std::move(outputVertices), std::move(outputIndices));
    if (sourceToCluster) *sourceToCluster = std::move(remap);
    if (clusterCounts) {
        clusterCounts->clear();
        clusterCounts->reserve(accumulated.size());
        for (const Accumulator& item : accumulated)
            clusterCounts->push_back(item.count);
    }
    return result;
}



// Triangle-subset LOD preserves every source vertex and therefore preserves
// joint influences and morph target indexing for CPU-deformed GLB meshes.
// It reduces index/triangle work; it intentionally does not claim to reduce
// the vertex skinning cost.
inline Mesh generateTriangleSubsetLod(const Mesh& source, size_t triangleStride) {
    if (!source.isValid() || triangleStride < 2) return Mesh{};
    const auto& vertices = source.getVertices();
    const auto& indices = source.getIndices();
    std::vector<Vertex> copied(vertices.begin(), vertices.end());
    std::vector<uint32_t> reduced;
    const size_t triangleCount = indices.size() / 3;
    reduced.reserve(((triangleCount + triangleStride - 1) / triangleStride) * 3);
    for (size_t triangle = 0; triangle < triangleCount; triangle += triangleStride) {
        const size_t offset = triangle * 3;
        reduced.push_back(indices[offset]);
        reduced.push_back(indices[offset + 1]);
        reduced.push_back(indices[offset + 2]);
    }
    if (reduced.empty()) return Mesh{};
    Mesh output;
    output.setData(std::move(copied), std::move(reduced));
    return output;
}


inline std::vector<uint32_t> generateTriangleSubsetIndices(
        const Mesh& source, size_t triangleStride) {
    std::vector<uint32_t> result;
    if (!source.isValid() || triangleStride < 2) return result;
    const auto& indices = source.getIndices();
    const size_t triangles = indices.size() / 3;
    result.reserve(((triangles + triangleStride - 1) / triangleStride) * 3);
    for (size_t triangle = 0; triangle < triangles; triangle += triangleStride) {
        const size_t offset = triangle * 3;
        result.push_back(indices[offset]);
        result.push_back(indices[offset + 1]);
        result.push_back(indices[offset + 2]);
    }
    return result;
}

} // namespace rendering
} // namespace nova
