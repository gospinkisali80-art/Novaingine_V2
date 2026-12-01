#pragma once
#include "Mesh.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <utility>

namespace nova {
class MeshModeling {
    static Vertex midpoint(const Vertex& a, const Vertex& b) {
        return Vertex((a.position+b.position)*0.5f, normalize(a.normal+b.normal),
                      (a.u+b.u)*0.5f, (a.v+b.v)*0.5f);
    }
    static Vec3 faceNormal(const Vertex& a,const Vertex& b,const Vertex& c) {
        return normalize(cross(b.position-a.position,c.position-a.position));
    }
public:
    static bool extrudeFace(Mesh& mesh,size_t face,float distance) {
        if(!mesh.isValid() || face>=mesh.triangleCount() || !std::isfinite(distance)) return false;
        auto v=mesh.getVertices(); auto ix=mesh.getIndices();
        size_t k=face*3; uint32_t a=ix[k],b=ix[k+1],c=ix[k+2];
        Vec3 n=faceNormal(v[a],v[b],v[c]);
        if(length(n)<0.001f) return false;
        uint32_t base=(uint32_t)v.size();
        for(uint32_t old:{a,b,c}) { Vertex q=v[old]; q.position=q.position+n*distance; v.push_back(q); }
        // Keep the original base face and add a raised cap plus three side walls.
        uint32_t A=base,B=base+1,C=base+2;
        ix.insert(ix.end(),{A,C,B, a,b,B, a,B,A, b,c,C, b,C,B, c,a,A, c,A,C});
        mesh.setData(std::move(v),std::move(ix)); mesh.recalculateNormals(); return mesh.isValid();
    }
    static bool insetFace(Mesh& mesh,size_t face,float amount) {
        if(!mesh.isValid() || face>=mesh.triangleCount() || amount<=0.0f || amount>=0.95f) return false;
        auto v=mesh.getVertices(); auto ix=mesh.getIndices(); size_t k=face*3;
        uint32_t a=ix[k],b=ix[k+1],c=ix[k+2];
        Vec3 center=(v[a].position+v[b].position+v[c].position)/3.0f;
        uint32_t base=(uint32_t)v.size();
        for(uint32_t old:{a,b,c}) { Vertex q=v[old]; q.position=center+(q.position-center)*(1.0f-amount); v.push_back(q); }
        uint32_t A=base,B=base+1,C=base+2;
        ix[k]=A; ix[k+1]=B; ix[k+2]=C;
        ix.insert(ix.end(),{a,b,B,a,B,A, b,c,C,b,C,B, c,a,A,c,A,C});
        mesh.setData(std::move(v),std::move(ix)); mesh.recalculateNormals(); return mesh.isValid();
    }
    using Edge = std::pair<uint32_t, uint32_t>;

    static uint64_t edgeKey(uint32_t a, uint32_t b) {
        if (a > b) std::swap(a, b);
        return (static_cast<uint64_t>(a) << 32) | b;
    }

    // Stable first-use ordering shared by component picking, highlights and bevel.
    static std::vector<Edge> uniqueEdges(const Mesh& mesh) {
        std::vector<Edge> edges;
        const auto& indices = mesh.getIndices();
        std::unordered_set<uint64_t> seen;
        seen.reserve(indices.size());
        for (size_t i = 0; i + 2 < indices.size(); i += 3) {
            const uint32_t tri[3] = {indices[i], indices[i + 1], indices[i + 2]};
            for (int e = 0; e < 3; ++e) {
                const uint32_t a = tri[e], b = tri[(e + 1) % 3];
                if (seen.insert(edgeKey(a, b)).second) {
                    edges.emplace_back(std::min(a, b), std::max(a, b));
                }
            }
        }
        return edges;
    }

    // Return the connected, nearly coplanar triangle region containing seedFace.
    // This gives triangulated quads and other planar patches one practical Edit
    // Mode face selection unit, while preserving curved surface triangles.
    // Resolve one or many selected triangle seeds into the union of their
    // connected coplanar regions. The edge-to-face adjacency is built once,
    // which keeps large mobile multi-selections from rescanning the whole mesh
    // for every selected component.
    static std::vector<size_t> coplanarFaceRegionUnion(
        const Mesh& mesh, const std::vector<size_t>& seedFaces) {
        std::vector<size_t> result;
        if (!mesh.isValid() || seedFaces.empty()) return result;

        const auto& vertices = mesh.getVertices();
        const auto& indices = mesh.getIndices();
        const size_t triangleCount = mesh.triangleCount();
        std::unordered_map<uint64_t, std::vector<size_t>> edgeFaces;
        edgeFaces.reserve(indices.size());
        for (size_t face = 0; face < triangleCount; ++face) {
            const size_t k = face * 3;
            const uint32_t tri[3] = {indices[k], indices[k + 1], indices[k + 2]};
            for (int e = 0; e < 3; ++e)
                edgeFaces[edgeKey(tri[e], tri[(e + 1) % 3])].push_back(face);
        }

        std::vector<uint8_t> visited(triangleCount, 0);
        std::vector<size_t> pending;
        for (size_t seedFace : seedFaces) {
            if (seedFace >= triangleCount || visited[seedFace]) continue;
            const size_t seedOffset = seedFace * 3;
            const Vec3 seedA = vertices[indices[seedOffset]].position;
            const Vec3 seedB = vertices[indices[seedOffset + 1]].position;
            const Vec3 seedC = vertices[indices[seedOffset + 2]].position;
            const Vec3 seedNormal = faceNormal(
                vertices[indices[seedOffset]],
                vertices[indices[seedOffset + 1]],
                vertices[indices[seedOffset + 2]]);
            if (length(seedNormal) < 0.0001f) {
                visited[seedFace] = 1;
                continue;
            }

            const float seedScale = std::max({
                length(seedB - seedA), length(seedC - seedB),
                length(seedA - seedC), 0.001f
            });
            const float planeTolerance = std::max(0.000001f, seedScale * 0.00001f);
            auto coplanar = [&](size_t face) {
                const size_t k = face * 3;
                const Vec3& a = vertices[indices[k]].position;
                const Vec3& b = vertices[indices[k + 1]].position;
                const Vec3& c = vertices[indices[k + 2]].position;
                const Vec3 n = faceNormal(vertices[indices[k]],
                                          vertices[indices[k + 1]],
                                          vertices[indices[k + 2]]);
                if (dot(n, seedNormal) < 0.9995f) return false;
                return std::fabs(dot(a - seedA, seedNormal)) <= planeTolerance &&
                       std::fabs(dot(b - seedA, seedNormal)) <= planeTolerance &&
                       std::fabs(dot(c - seedA, seedNormal)) <= planeTolerance;
            };

            pending.clear();
            pending.push_back(seedFace);
            visited[seedFace] = 1;
            while (!pending.empty()) {
                const size_t face = pending.back();
                pending.pop_back();
                result.push_back(face);
                const size_t k = face * 3;
                const uint32_t tri[3] = {indices[k], indices[k + 1], indices[k + 2]};
                for (int e = 0; e < 3; ++e) {
                    const auto found = edgeFaces.find(edgeKey(tri[e], tri[(e + 1) % 3]));
                    if (found == edgeFaces.end()) continue;
                    for (size_t neighbor : found->second) {
                        if (visited[neighbor]) continue;
                        if (coplanar(neighbor)) {
                            visited[neighbor] = 1;
                            pending.push_back(neighbor);
                        }
                    }
                }
            }
        }
        std::sort(result.begin(), result.end());
        return result;
    }

    static std::vector<size_t> coplanarFaceRegion(const Mesh& mesh, size_t seedFace) {
        return coplanarFaceRegionUnion(mesh, std::vector<size_t>{seedFace});
    }

    static size_t coplanarFaceRepresentative(const Mesh& mesh, size_t seedFace) {
        const auto region = coplanarFaceRegion(mesh, seedFace);
        return region.empty() ? seedFace : region.front();
    }

    static size_t coplanarFaceRepresentative(const Mesh& mesh, size_t seedFace) {
        const auto region = coplanarFaceRegion(mesh, seedFace);
        return region.empty() ? seedFace : region.front();
    }

    static int findUniqueEdgeIndex(const Mesh& mesh, uint32_t a, uint32_t b) {
        const uint64_t wanted = edgeKey(a, b);
        const auto edges = uniqueEdges(mesh);
        for (size_t i = 0; i < edges.size(); ++i) {
            if (edgeKey(edges[i].first, edges[i].second) == wanted)
                return static_cast<int>(i);
        }
        return -1;
    }

    // Extrudes a group of selected triangles as one connected region.
    // Internal selected edges are not given walls; only the region boundary is.
    static bool extrudeFaces(Mesh& mesh, const std::vector<size_t>& faces, float distance) {
        if (!mesh.isValid() || faces.empty() || !std::isfinite(distance) ||
            std::fabs(distance) < 0.0001f) return false;

        const auto& originalVertices = mesh.getVertices();
        const auto& originalIndices = mesh.getIndices();
        const size_t triangleCount = mesh.triangleCount();
        std::vector<uint8_t> selected(triangleCount, 0);
        for (size_t face : faces) {
            if (face >= triangleCount) return false;
            selected[face] = 1;
        }

        std::vector<Vec3> normalSums(originalVertices.size(), Vec3());
        std::unordered_map<uint64_t, int> edgeUse;
        std::unordered_map<uint64_t, Edge> orientedEdges;
        for (size_t face = 0; face < triangleCount; ++face) {
            if (!selected[face]) continue;
            const size_t k = face * 3;
            const uint32_t a = originalIndices[k], b = originalIndices[k + 1], c = originalIndices[k + 2];
            const Vec3 n = faceNormal(originalVertices[a], originalVertices[b], originalVertices[c]);
            if (length(n) < 0.0001f) return false;
            normalSums[a] = normalSums[a] + n;
            normalSums[b] = normalSums[b] + n;
            normalSums[c] = normalSums[c] + n;
            const uint32_t e[3][2] = {{a,b},{b,c},{c,a}};
            for (const auto& pair : e) {
                const uint64_t key = edgeKey(pair[0], pair[1]);
                ++edgeUse[key];
                if (orientedEdges.find(key) == orientedEdges.end())
                    orientedEdges.emplace(key, Edge(pair[0], pair[1]));
            }
        }

        std::vector<Vertex> vertices = originalVertices;
        const uint32_t missing = std::numeric_limits<uint32_t>::max();
        std::vector<uint32_t> moved(originalVertices.size(), missing);
        for (size_t i = 0; i < normalSums.size(); ++i) {
            if (length(normalSums[i]) < 0.0001f) continue;
            Vertex copy = originalVertices[i];
            copy.position = copy.position + normalize(normalSums[i]) * distance;
            moved[i] = static_cast<uint32_t>(vertices.size());
            vertices.push_back(copy);
        }

        std::vector<uint32_t> output;
        output.reserve(originalIndices.size() + faces.size() * 18);
        for (size_t face = 0; face < triangleCount; ++face) {
            if (!selected[face]) {
                const size_t k = face * 3;
                output.insert(output.end(), {
                    originalIndices[k], originalIndices[k + 1], originalIndices[k + 2]
                });
            }
        }
        for (size_t face = 0; face < triangleCount; ++face) {
            if (!selected[face]) continue;
            const size_t k = face * 3;
            const uint32_t a = originalIndices[k], b = originalIndices[k + 1], c = originalIndices[k + 2];
            if (moved[a] == missing || moved[b] == missing || moved[c] == missing) return false;
            output.insert(output.end(), {moved[a], moved[b], moved[c]});
        }
        for (const auto& entry : edgeUse) {
            if (entry.second != 1) continue;
            const auto oriented = orientedEdges.find(entry.first);
            if (oriented == orientedEdges.end()) continue;
            const uint32_t a = oriented->second.first, b = oriented->second.second;
            if (moved[a] == missing || moved[b] == missing) return false;
            output.insert(output.end(), {a, b, moved[b], a, moved[b], moved[a]});
        }

        mesh.setData(std::move(vertices), std::move(output));
        mesh.recalculateNormals();
        return mesh.isValid();
    }

    // Insets selected triangles independently while retaining each original face slot.
    // Insets each connected selected triangle region as one patch. Shared
    // internal edges remain internal; only the region boundary receives walls.
    // This avoids the cracks and duplicate internal walls produced by insetting
    // each selected triangle independently.
    // Insets each connected selected triangle region as one patch. Shared
    // internal edges stay internal; only the selected region boundary receives
    // side walls, avoiding the duplicate seam walls of per-triangle inset.
    static bool insetFaces(Mesh& mesh, const std::vector<size_t>& faces, float amount) {
        if (!mesh.isValid() || faces.empty() || !std::isfinite(amount) ||
            amount <= 0.0f || amount >= 0.95f) return false;

        const auto& originalVertices = mesh.getVertices();
        const auto& originalIndices = mesh.getIndices();
        const size_t triangleCount = originalIndices.size() / 3;
        std::vector<uint8_t> selected(triangleCount, 0);
        std::vector<size_t> selectedFaces;
        selectedFaces.reserve(faces.size());
        for (size_t face : faces) {
            if (face >= triangleCount) return false;
            if (!selected[face]) {
                selected[face] = 1;
                selectedFaces.push_back(face);
            }
        }
        if (selectedFaces.empty()) return false;

        // Union selected triangles that share a topological edge.
        std::vector<size_t> parent(triangleCount);
        for (size_t i = 0; i < triangleCount; ++i) parent[i] = i;
        auto findRoot = [&](size_t value) {
            size_t root = value;
            while (parent[root] != root) root = parent[root];
            while (parent[value] != value) {
                const size_t next = parent[value];
                parent[value] = root;
                value = next;
            }
            return root;
        };
        std::unordered_map<uint64_t, size_t> firstSelectedFace;
        firstSelectedFace.reserve(selectedFaces.size() * 3);
        for (size_t face : selectedFaces) {
            const size_t k = face * 3;
            const uint32_t tri[3] = {
                originalIndices[k], originalIndices[k + 1], originalIndices[k + 2]
            };
            for (int e = 0; e < 3; ++e) {
                const uint64_t key = edgeKey(tri[e], tri[(e + 1) % 3]);
                auto inserted = firstSelectedFace.emplace(key, face);
                if (!inserted.second) {
                    const size_t a = findRoot(face);
                    const size_t b = findRoot(inserted.first->second);
                    if (a != b) parent[b] = a;
                }
            }
        }

        std::unordered_map<size_t, std::vector<size_t>> regions;
        for (size_t face : selectedFaces)
            regions[findRoot(face)].push_back(face);

        struct RegionInset {
            std::unordered_map<uint32_t, uint32_t> moved;
            std::vector<std::pair<uint32_t, uint32_t>> boundary;
        };
        std::unordered_map<size_t, RegionInset> insetRegions;
        insetRegions.reserve(regions.size());
        std::vector<Vertex> vertices = originalVertices;

        for (const auto& regionEntry : regions) {
            const size_t regionId = regionEntry.first;
            const std::vector<size_t>& regionFaces = regionEntry.second;
            std::unordered_set<uint32_t> regionVertices;
            std::unordered_map<uint64_t, std::pair<uint32_t, uint32_t>> edgeDirections;
            std::unordered_map<uint64_t, int> edgeUses;
            regionVertices.reserve(regionFaces.size() * 2);
            edgeDirections.reserve(regionFaces.size() * 3);
            edgeUses.reserve(regionFaces.size() * 3);
            Vec3 regionCenter;
            Vec3 regionNormal;

            for (size_t face : regionFaces) {
                const size_t k = face * 3;
                const uint32_t a = originalIndices[k];
                const uint32_t b = originalIndices[k + 1];
                const uint32_t c = originalIndices[k + 2];
                if (a >= originalVertices.size() || b >= originalVertices.size() ||
                    c >= originalVertices.size()) return false;
                regionVertices.insert(a);
                regionVertices.insert(b);
                regionVertices.insert(c);
                regionNormal = regionNormal + cross(
                    originalVertices[b].position - originalVertices[a].position,
                    originalVertices[c].position - originalVertices[a].position);
                const uint32_t edgeA[3] = {a, b, c};
                const uint32_t edgeB[3] = {b, c, a};
                for (int e = 0; e < 3; ++e) {
                    const uint64_t key = edgeKey(edgeA[e], edgeB[e]);
                    ++edgeUses[key];
                    if (edgeDirections.find(key) == edgeDirections.end())
                        edgeDirections.emplace(key, std::make_pair(edgeA[e], edgeB[e]));
                }
            }
            if (regionVertices.empty()) return false;

            for (uint32_t index : regionVertices)
                regionCenter = regionCenter + originalVertices[index].position;
            regionCenter = regionCenter / static_cast<float>(regionVertices.size());
            const Vec3 normal = normalize(regionNormal);

            float boundaryLength = 0.0f;
            size_t boundaryCount = 0;
            for (const auto& edge : edgeUses) {
                if (edge.second != 1) continue;
                const auto direction = edgeDirections.at(edge.first);
                boundaryLength += length(originalVertices[direction.first].position -
                                         originalVertices[direction.second].position);
                ++boundaryCount;
            }
            if (boundaryCount == 0) {
                for (const auto& edge : edgeDirections) {
                    boundaryLength += length(originalVertices[edge.second.first].position -
                                             originalVertices[edge.second.second].position);
                    ++boundaryCount;
                }
            }
            const float characteristicLength = boundaryCount > 0
                ? boundaryLength / static_cast<float>(boundaryCount) : 1.0f;
            const float requestedInset = characteristicLength * amount * 0.5f;

            RegionInset& inset = insetRegions[regionId];
            inset.moved.reserve(regionVertices.size());
            for (uint32_t index : regionVertices) {
                const Vec3 point = originalVertices[index].position;
                const Vec3 inward = regionCenter - point;
                const Vec3 tangent = inward - normal * dot(inward, normal);
                const float distance = length(tangent);
                if (distance <= 0.00001f) {
                    inset.moved.emplace(index, index);
                    continue;
                }
                Vertex inner = originalVertices[index];
                const float step = std::min(requestedInset, distance * 0.45f);
                inner.position = point + tangent * (step / distance);
                const uint32_t newIndex = static_cast<uint32_t>(vertices.size());
                vertices.push_back(inner);
                inset.moved.emplace(index, newIndex);
            }

            for (const auto& edge : edgeUses) {
                if (edge.second != 1) continue;
                inset.boundary.push_back(edgeDirections.at(edge.first));
            }
        }

        std::vector<uint32_t> output;
        output.reserve(originalIndices.size() + selectedFaces.size() * 6);
        for (size_t face = 0; face < triangleCount; ++face) {
            const size_t k = face * 3;
            const uint32_t a = originalIndices[k];
            const uint32_t b = originalIndices[k + 1];
            const uint32_t c = originalIndices[k + 2];
            if (!selected[face]) {
                output.insert(output.end(), {a, b, c});
                continue;
            }
            const size_t root = findRoot(face);
            const auto region = insetRegions.find(root);
            if (region == insetRegions.end()) return false;
            output.insert(output.end(), {
                region->second.moved.at(a),
                region->second.moved.at(b),
                region->second.moved.at(c)
            });
        }

        for (const auto& regionEntry : insetRegions) {
            const auto& moved = regionEntry.second.moved;
            for (const auto& edge : regionEntry.second.boundary) {
                const uint32_t a = edge.first;
                const uint32_t b = edge.second;
                output.insert(output.end(), {
                    a, b, moved.at(b),
                    a, moved.at(b), moved.at(a)
                });
            }
        }

        mesh.setData(std::move(vertices), std::move(output));
        mesh.recalculateNormals();
        return mesh.isValid();
    }

    // Splits every incident triangle for a group of selected, topological edges in one pass.
    static bool bevelEdges(Mesh& mesh, const std::vector<size_t>& selectedEdges, float width) {
        if (!mesh.isValid() || selectedEdges.empty() || !std::isfinite(width) || width <= 0.0f)
            return false;

        const auto edges = uniqueEdges(mesh);
        std::unordered_set<uint64_t> selectedKeys;
        for (size_t index : selectedEdges) {
            if (index >= edges.size()) return false;
            selectedKeys.insert(edgeKey(edges[index].first, edges[index].second));
        }
        if (selectedKeys.empty()) return false;

        auto vertices = mesh.getVertices();
        const auto& indices = mesh.getIndices();
        std::unordered_map<uint64_t, uint32_t> midpoints;
        midpoints.reserve(selectedKeys.size());
        for (const auto& edge : edges) {
            const uint64_t key = edgeKey(edge.first, edge.second);
            if (selectedKeys.find(key) == selectedKeys.end()) continue;
            const uint32_t a = edge.first, b = edge.second;
            Vertex mid = midpoint(vertices[a], vertices[b]);
            const Vec3 center = (vertices[a].position + vertices[b].position) * 0.5f;
            Vec3 toward = normalize(vertices[a].normal + vertices[b].normal);
            if (length(toward) < 0.0001f) toward = normalize(vertices[a].normal);
            mid.position = center + toward * std::min(width, 0.5f);
            const uint32_t id = static_cast<uint32_t>(vertices.size());
            vertices.push_back(mid);
            midpoints.emplace(key, id);
        }

        std::vector<uint32_t> output;
        output.reserve(indices.size() + selectedKeys.size() * 12);
        auto midFor = [&](uint32_t a, uint32_t b) -> uint32_t {
            auto found = midpoints.find(edgeKey(a, b));
            return found == midpoints.end() ? std::numeric_limits<uint32_t>::max() : found->second;
        };

        for (size_t i = 0; i + 2 < indices.size(); i += 3) {
            const uint32_t a = indices[i], b = indices[i + 1], c = indices[i + 2];
            const uint32_t ab = midFor(a, b), bc = midFor(b, c), ca = midFor(c, a);
            const bool splitAB = ab != std::numeric_limits<uint32_t>::max();
            const bool splitBC = bc != std::numeric_limits<uint32_t>::max();
            const bool splitCA = ca != std::numeric_limits<uint32_t>::max();
            const int splitCount = static_cast<int>(splitAB) + static_cast<int>(splitBC) + static_cast<int>(splitCA);

            if (splitCount == 0) {
                output.insert(output.end(), {a, b, c});
            } else if (splitCount == 1) {
                if (splitAB) output.insert(output.end(), {a, ab, c, ab, b, c});
                else if (splitBC) output.insert(output.end(), {a, b, bc, a, bc, c});
                else output.insert(output.end(), {a, b, ca, ca, b, c});
            } else if (splitCount == 2) {
                if (splitAB && splitBC)
                    output.insert(output.end(), {a, ab, c, ab, bc, c, ab, b, bc});
                else if (splitBC && splitCA)
                    output.insert(output.end(), {b, bc, a, bc, ca, a, bc, c, ca});
                else
                    output.insert(output.end(), {c, ca, b, ca, ab, b, ca, a, ab});
            } else {
                output.insert(output.end(), {a, ab, ca, ab, b, bc, ca, bc, c, ab, bc, ca});
            }
        }

        mesh.setData(std::move(vertices), std::move(output));
        mesh.recalculateNormals();
        return mesh.isValid();
    }

    static bool bevelEdge(Mesh& mesh, size_t edge, float width) {
        return bevelEdges(mesh, std::vector<size_t>{edge}, width);
    }

    static bool loopCut(Mesh& mesh) { return subdivide(mesh,1); }
    static bool subdivide(Mesh& mesh,int levels) {
        if(!mesh.isValid() || levels<1 || levels>3) return false;
        for(int level=0;level<levels;level++) {
            if(mesh.triangleCount()>75000) return false;
            auto v=mesh.getVertices(); const auto ix=mesh.getIndices();
            std::unordered_map<uint64_t,uint32_t> mids;
            auto getMid=[&](uint32_t a,uint32_t b)->uint32_t {
                uint32_t lo=std::min(a,b),hi=std::max(a,b);
                uint64_t key=(uint64_t(lo)<<32)|hi;
                auto it=mids.find(key); if(it!=mids.end()) return it->second;
                uint32_t id=(uint32_t)v.size(); v.push_back(midpoint(v[a],v[b])); mids[key]=id; return id;
            };
            std::vector<uint32_t> out; out.reserve(ix.size()*4);
            for(size_t i=0;i<ix.size();i+=3) {
                uint32_t a=ix[i],b=ix[i+1],c=ix[i+2];
                uint32_t ab=getMid(a,b),bc=getMid(b,c),ca=getMid(c,a);
                out.insert(out.end(),{a,ab,ca,ab,b,bc,ca,bc,c,ab,bc,ca});
            }
            mesh.setData(std::move(v),std::move(out)); mesh.recalculateNormals();
            if(mesh.vertexCount()>180000 || mesh.triangleCount()>300000) return false;
        }
        return mesh.isValid();
    }
    static bool mergeNearby(Mesh& mesh,float tolerance) {
        if(!mesh.isValid() || tolerance<=0.0f || mesh.vertexCount()>12000) return false;
        auto v=mesh.getVertices(); const auto ix=mesh.getIndices();
        std::vector<uint32_t> remap(v.size());
        for(size_t i=0;i<v.size();i++) {
            remap[i]=(uint32_t)i;
            for(size_t j=0;j<i;j++) if(length(v[i].position-v[j].position)<=tolerance) { remap[i]=remap[j]; break; }
        }
        std::vector<Vertex> outV; std::vector<uint32_t> map(v.size());
        for(size_t i=0;i<v.size();i++) {
            uint32_t root=remap[i];
            if(root==(uint32_t)i) { map[i]=(uint32_t)outV.size(); outV.push_back(v[i]); }
            else map[i]=map[root];
        }
        std::vector<uint32_t> outI; outI.reserve(ix.size());
        for(size_t i=0;i<ix.size();i+=3) {
            uint32_t a=map[ix[i]],b=map[ix[i+1]],c=map[ix[i+2]];
            if(a!=b&&b!=c&&a!=c) outI.insert(outI.end(),{a,b,c});
        }
        if(outI.empty()) return false;
        mesh.setData(std::move(outV),std::move(outI)); mesh.recalculateNormals(); return mesh.isValid();
    }
    static bool knifeTriangle(Mesh& mesh,size_t face) {
        // A deterministic face split primitive: subdivides the chosen triangle into four
        // triangles using edge midpoints. It is a real topology cut, not a visual overlay.
        if(!mesh.isValid() || face>=mesh.triangleCount()) return false;
        auto v=mesh.getVertices(); auto ix=mesh.getIndices(); size_t k=face*3;
        uint32_t a=ix[k],b=ix[k+1],c=ix[k+2];
        uint32_t ab=(uint32_t)v.size(); v.push_back(midpoint(v[a],v[b]));
        uint32_t bc=(uint32_t)v.size(); v.push_back(midpoint(v[b],v[c]));
        uint32_t ca=(uint32_t)v.size(); v.push_back(midpoint(v[c],v[a]));
        ix.erase(ix.begin()+k,ix.begin()+k+3);
        ix.insert(ix.begin()+k,{a,ab,ca,ab,b,bc,ca,bc,c,ab,bc,ca});
        mesh.setData(std::move(v),std::move(ix)); mesh.recalculateNormals(); return mesh.isValid();
    }
};
}
