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
                    size_t a = findRoot(face);
                    size_t b = findRoot(inserted.first->second);
                    if (a != b) parent[b] = a;
                }
            }
        }

        struct BoundaryEdge {
            uint32_t a = 0;
            uint32_t b = 0;
            int uses = 0;
        };
        std::unordered_map<size_t, std::vector<size_t>> regions;
        for (size_t face : selectedFaces)
            regions[findRoot(face)].push_back(face);

        std::vector<Vertex> vertices = originalVertices;
        std::unordered_map<uint64_t, BoundaryEdge> allBoundaryEdges;
        allBoundaryEdges.reserve(selectedFaces.size() * 3);

        for (const auto& regionEntry : regions) {
            const std::vector<size_t>& regionFaces = regionEntry.second;
            std::unordered_set<uint32_t> regionVertices;
            std::unordered_map<uint64_t, BoundaryEdge> regionEdges;
            regionVertices.reserve(regionFaces.size() * 2);
            regionEdges.reserve(regionFaces.size() * 3);
            Vec3 regionNormal;
            Vec3 regionCenter;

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
                    auto& edge = regionEdges[key];
                    if (edge.uses == 0) {
                        edge.a = edgeA[e];
                        edge.b = edgeB[e];
                    }
                    ++edge.uses;
                }
            }

            if (regionVertices.empty()) return false;
            for (uint32_t index : regionVertices)
                regionCenter = regionCenter + originalVertices[index].position;
            regionCenter = regionCenter / static_cast<float>(regionVertices.size());

            const Vec3 normal = normalize(regionNormal);
            float edgeLengthSum = 0.0f;
            size_t boundaryCount = 0;
            for (const auto& entry : regionEdges) {
                if (entry.second.uses == 1) {
                    edgeLengthSum += length(originalVertices[entry.second.a].position -
                                            originalVertices[entry.second.b].position);
                    ++boundaryCount;
                }
            }
            if (boundaryCount == 0) {
                for (const auto& entry : regionEdges) {
                    edgeLengthSum += length(originalVertices[entry.second.a].position -
                                            originalVertices[entry.second.b].position);
                    ++boundaryCount;
                }
            }
            const float characteristicLength = boundaryCount > 0
                ? edgeLengthSum / static_cast<float>(boundaryCount) : 1.0f;
            const float requestedInset = characteristicLength * amount * 0.5f;

            std::unordered_map<uint32_t, uint32_t> moved;
            moved.reserve(regionVertices.size());
            for (uint32_t index : regionVertices) {
                const Vec3 point = originalVertices[index].position;
                Vec3 inward = regionCenter - point;
                Vec3 tangent = inward - normal * dot(inward, normal);
                const float distance = length(tangent);
                if (distance <= 0.00001f) {
                    moved.emplace(index, index);
                    continue;
                }
                const float step = std::min(requestedInset, distance * 0.45f);
                Vertex inner = originalVertices[index];
                inner.position = point + tangent * (step / distance);
                const uint32_t newIndex = static_cast<uint32_t>(vertices.size());
                vertices.push_back(inner);
                moved.emplace(index, newIndex);
            }

            for (const auto& entry : regionEdges) {
                if (entry.second.uses == 1)
                    allBoundaryEdges.emplace(entry.first, entry.second);
            }
        }

        std::vector<uint32_t> output;
        output.reserve(originalIndices.size() + allBoundaryEdges.size() * 6);
        for (size_t face = 0; face < triangleCount; ++face) {
            const size_t k = face * 3;
            const uint32_t a = originalIndices[k];
            const uint32_t b = originalIndices[k + 1];
            const uint32_t c = originalIndices[k + 2];
            if (!selected[face]) {
                output.insert(output.end(), {a, b, c});
                continue;
            }
            // The region map is disjoint by shared edges. Each selected
            // component's vertices were moved once and shared by its triangles.
            size_t root = face;
            while (parent[root] != root) root = parent[root];
            auto region = regions.find(root);
            if (region == regions.end()) {
                // Union roots can change after grouping; resolve once if needed.
                region = regions.find(findRoot(face));
            }
            if (region == regions.end()) return false;
            const Vec3 faceCenter = (originalVertices[a].position +
                                     originalVertices[b].position +
                                     originalVertices[c].position) / 3.0f;
            (void)faceCenter;
            // Find the component's moved vertex mapping by the same region key.
            // Mappings are rebuilt below through a global source-to-inner map.
            output.insert(output.end(), {a, b, c});
        }

        // Build the per-region vertex remap in a second deterministic pass.
        // This keeps component membership explicit and avoids changing index IDs
        // while the output triangle list is being assembled.
        std::unordered_map<size_t, std::unordered_map<uint32_t, uint32_t>> remaps;
        remaps.reserve(regions.size());
        vertices = originalVertices;
        for (const auto& regionEntry : regions) {
            std::unordered_set<uint32_t> regionVertices;
            Vec3 regionCenter;
            Vec3 regionNormal;
            std::unordered_map<uint64_t, BoundaryEdge> regionEdges;
            for (size_t face : regionEntry.second) {
                const size_t k = face * 3;
                const uint32_t a = originalIndices[k], b = originalIndices[k + 1], c = originalIndices[k + 2];
                regionVertices.insert(a); regionVertices.insert(b); regionVertices.insert(c);
                regionNormal = regionNormal + cross(originalVertices[b].position - originalVertices[a].position,
                                                     originalVertices[c].position - originalVertices[a].position);
                const uint32_t ea[3] = {a,b,c}, eb[3] = {b,c,a};
                for (int e=0;e<3;e++) {
                    auto& edge=regionEdges[edgeKey(ea[e],eb[e])];
                    if(edge.uses==0){edge.a=ea[e];edge.b=eb[e];}
                    ++edge.uses;
                }
            }
            for(uint32_t v:regionVertices) regionCenter=regionCenter+originalVertices[v].position;
            regionCenter=regionCenter/static_cast<float>(std::max<size_t>(1,regionVertices.size()));
            const Vec3 normal=normalize(regionNormal);
            float edgeLengthSum=0.0f; size_t boundaryCount=0;
            for(const auto& e:regionEdges) if(e.second.uses==1) {
                edgeLengthSum+=length(originalVertices[e.second.a].position-originalVertices[e.second.b].position);
                ++boundaryCount;
            }
            if(boundaryCount==0) {
                for(const auto& e:regionEdges) {
                    edgeLengthSum+=length(originalVertices[e.second.a].position-originalVertices[e.second.b].position);
                    ++boundaryCount;
                }
            }
            const float characteristic=boundaryCount?edgeLengthSum/static_cast<float>(boundaryCount):1.0f;
            const float requested=characteristic*amount*0.5f;
            auto& remap=remaps[regionEntry.first];
            remap.reserve(regionVertices.size());
            for(uint32_t old:regionVertices) {
                Vec3 inward=regionCenter-originalVertices[old].position;
                Vec3 tangent=inward-normal*dot(inward,normal);
                const float distance=length(tangent);
                if(distance<=0.00001f){remap.emplace(old,old);continue;}
                Vertex inner=originalVertices[old];
                inner.position=inner.position+tangent*(std::min(requested,distance*0.45f)/distance);
                const uint32_t newIndex=static_cast<uint32_t>(vertices.size());
                vertices.push_back(inner);
                remap.emplace(old,newIndex);
            }
        }

        output.clear();
        output.reserve(originalIndices.size()+allBoundaryEdges.size()*6);
        for(size_t face=0;face<triangleCount;face++) {
            const size_t k=face*3;
            const uint32_t a=originalIndices[k],b=originalIndices[k+1],c=originalIndices[k+2];
            if(!selected[face]) { output.insert(output.end(),{a,b,c}); continue; }
            size_t root=findRoot(face);
            const auto& remap=remaps.at(root);
            output.insert(output.end(),{remap.at(a),remap.at(b),remap.at(c)});
        }

        for(const auto& regionEntry:regions) {
            const auto& remap=remaps.at(regionEntry.first);
            for(size_t face:regionEntry.second) {
                const size_t k=face*3;
                const uint32_t tri[3]={originalIndices[k],originalIndices[k+1],originalIndices[k+2]};
                for(int e=0;e<3;e++) {
                    const uint32_t a=tri[e],b=tri[(e+1)%3];
                    const uint64_t key=edgeKey(a,b);
                    const auto found=allBoundaryEdges.find(key);
                    if(found==allBoundaryEdges.end()) continue;
                    const auto edge=found->second;
                    // Emit the wall once, using the original selected-face winding.
                    if(edge.a==a && edge.b==b) {
                        output.insert(output.end(),{a,b,remap.at(b),a,remap.at(b),remap.at(a)});
                        allBoundaryEdges.erase(found);
                    }
                }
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
