#pragma once

#include <GLES3/gl3.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <queue>
#include <unordered_map>
#include <utility>
#include <vector>
#include "Mesh.h"

namespace nova {

// CPU-authoritative sculpt surface. GPU chunk buffers are disposable caches.
class SculptMesh {
public:
    struct AABB {
        Vec3 lo{ std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() };
        Vec3 hi{ -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max() };
        void add(const Vec3& p) {
            lo.x=std::min(lo.x,p.x); lo.y=std::min(lo.y,p.y); lo.z=std::min(lo.z,p.z);
            hi.x=std::max(hi.x,p.x); hi.y=std::max(hi.y,p.y); hi.z=std::max(hi.z,p.z);
        }
        void merge(const AABB& b) { add(b.lo); add(b.hi); }
        bool hit(const Vec3& o,const Vec3& d,float maxT) const {
            float t0=0.0f,t1=maxT;
            const float ov[3]={o.x,o.y,o.z}, dv[3]={d.x,d.y,d.z};
            const float mn[3]={lo.x,lo.y,lo.z}, mx[3]={hi.x,hi.y,hi.z};
            for(int i=0;i<3;i++){
                if(std::fabs(dv[i])<1e-8f){ if(ov[i]<mn[i]||ov[i]>mx[i]) return false; }
                else { float a=(mn[i]-ov[i])/dv[i], b=(mx[i]-ov[i])/dv[i]; if(a>b)std::swap(a,b); t0=std::max(t0,a); t1=std::min(t1,b); if(t1<t0)return false; }
            }
            return true;
        }
    };
    struct Chunk {
        std::vector<uint32_t> triangles;
        AABB bounds;
        GLuint vao=0,vbo=0,ibo=0;
        GLsizei indexCount=0;
        bool dirty=true;
        bool allocated=false;
        void release(){ if(ibo)glDeleteBuffers(1,&ibo); if(vbo)glDeleteBuffers(1,&vbo); if(vao)glDeleteVertexArrays(1,&vao); vao=vbo=ibo=0; indexCount=0; }
    };
    struct Hit { bool found=false; float distance=0; Vec3 point{},normal{}; uint32_t triangle=0; };
    struct BVHNode { AABB bounds; int left=-1,right=-1,parent=-1; uint32_t first=0,count=0; bool leaf()const{return left<0;} };
    struct WeightedVertex {
        uint32_t index=0;
        float weight=0.0f;
        bool mirrored=false;
        int radialCopy=0;
    };
    struct MultiresLevel {
        std::vector<Vec3> positions;
        std::vector<uint32_t> indices;
        std::vector<float> mask;
        std::vector<uint32_t> faceSets;
        std::vector<uint32_t> parentA,parentB;
        std::vector<Vec3> detail;
        std::vector<float> maskDetail;
    };
    struct FaceEdgeRef { uint64_t key=0; uint32_t triangle=0; };

    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<uint32_t> indices;
    std::vector<float> mask;
    std::vector<uint32_t> adjacencyOffsets;
    std::vector<uint32_t> adjacency;
    std::vector<uint32_t> faceOffsets;
    std::vector<uint32_t> vertexTriangles;
    std::vector<Chunk> chunks;
    std::vector<BVHNode> bvh;
    std::vector<uint32_t> triangleOrder;
    std::vector<uint32_t> triangleLeaf;
    std::vector<uint32_t> triangleChunk;
    std::vector<uint32_t> faceSetIds;
    std::vector<uint32_t> triangleAdjacencyOffsets,triangleAdjacency;
    std::vector<MultiresLevel> multiresLevels;
    int activeMultiresLevel=0;
    uint32_t activeFaceSet=1;
    bool showFaceSets=false;
    bool dynamicTopologyPending=false;
    Vec3 dynamicTopologyMin{std::numeric_limits<float>::max(),std::numeric_limits<float>::max(),std::numeric_limits<float>::max()};
    Vec3 dynamicTopologyMax{-std::numeric_limits<float>::max(),-std::numeric_limits<float>::max(),-std::numeric_limits<float>::max()};
    float dynamicTopologyTargetEdge=0.0f;

    // Reused worker-side scratch buffers. Sculpt strokes can generate hundreds
    // of dabs; retaining these avoids repeatedly allocating mesh-sized arrays.
    mutable std::vector<uint32_t> queryVisitStamp;
    mutable uint32_t queryVisitCounter=0;
    std::vector<uint32_t> bvhVisitStamp;
    uint32_t bvhVisitCounter=0;
    std::vector<uint32_t> touchedVisitStamp;
    uint32_t touchedVisitCounter=0;
    std::vector<uint32_t> touchedVerticesScratch;
    std::vector<uint32_t> chunkVisitStamp;
    uint32_t chunkVisitCounter=0;
    std::vector<uint32_t> dirtyChunksScratch;
    std::vector<WeightedVertex> affectedScratch;
    std::vector<Vec3> neighborAverageScratch;

    SculptMesh()=default;
    ~SculptMesh(){ releaseGpu(); }
    SculptMesh(const SculptMesh&)=delete;
    SculptMesh& operator=(const SculptMesh&)=delete;
    SculptMesh(SculptMesh&& o) noexcept { moveFrom(std::move(o)); }
    SculptMesh& operator=(SculptMesh&& o) noexcept { if(this!=&o){releaseGpu();moveFrom(std::move(o));}return *this; }

    static SculptMesh cubeSphere(int subdivisions=64,float radius=1.0f){
        SculptMesh out;
        subdivisions=std::clamp(subdivisions,2,128);
        const int n=subdivisions;
        struct Key { int x,y,z; bool operator==(const Key& b)const{return x==b.x&&y==b.y&&z==b.z;} };
        struct Hash { size_t operator()(const Key& k)const { size_t h=(uint32_t)k.x*73856093u; h^=(uint32_t)k.y*19349663u; h^=(uint32_t)k.z*83492791u; return h; } };
        std::unordered_map<Key,uint32_t,Hash> weld;
        weld.reserve((size_t)6*(n+1)*(n+1));
        auto add=[&](int x,int y,int z){
            const float q=100000.0f;
            Key key{(int)std::lround(x*q/n),(int)std::lround(y*q/n),(int)std::lround(z*q/n)};
            auto it=weld.find(key); if(it!=weld.end())return it->second;
            Vec3 p=normalize(Vec3((float)x/n,(float)y/n,(float)z/n))*radius;
            uint32_t id=(uint32_t)out.positions.size(); weld.emplace(key,id);
            out.positions.push_back(p); return id;
        };
        // Each face uses a consistent outward winding.
        for(int face=0;face<6;face++){
            for(int y=0;y<=n;y++) for(int x=0;x<=n;x++){
                int a=-n+2*x, b=-n+2*y, X=0,Y=0,Z=0;
                if(face==0){X=n;Y=b;Z=a;}
                if(face==1){X=-n;Y=b;Z=-a;}
                if(face==2){X=a;Y=n;Z=-b;}
                if(face==3){X=a;Y=-n;Z=b;}
                if(face==4){X=a;Y=b;Z=n;}
                if(face==5){X=-a;Y=b;Z=-n;}
                (void)add(X,Y,Z);
            }
            uint32_t base=(uint32_t)out.positions.size(); // not used for welded indices
            (void)base;
        }
        // Recreate face grids through the weld map, then emit outward triangles.
        for(int face=0;face<6;face++){
            std::vector<uint32_t> grid((size_t)(n+1)*(n+1));
            for(int y=0;y<=n;y++) for(int x=0;x<=n;x++){
                int a=-n+2*x,b=-n+2*y,X=0,Y=0,Z=0;
                if(face==0){X=n;Y=b;Z=a;}
                if(face==1){X=-n;Y=b;Z=-a;}
                if(face==2){X=a;Y=n;Z=-b;}
                if(face==3){X=a;Y=-n;Z=b;}
                if(face==4){X=a;Y=b;Z=n;}
                if(face==5){X=-a;Y=b;Z=-n;}
                Key key{(int)std::lround(X*100000.0f/n),(int)std::lround(Y*100000.0f/n),(int)std::lround(Z*100000.0f/n)};
                grid[(size_t)y*(n+1)+x]=weld.at(key);
            }
            for(int y=0;y<n;y++)for(int x=0;x<n;x++){
                uint32_t a=grid[(size_t)y*(n+1)+x],b=grid[(size_t)y*(n+1)+x+1],
                         c=grid[(size_t)(y+1)*(n+1)+x],d=grid[(size_t)(y+1)*(n+1)+x+1];
                auto emit=[&](uint32_t i,uint32_t j,uint32_t k){
                    Vec3 nn=cross(out.positions[j]-out.positions[i],out.positions[k]-out.positions[i]);
                    Vec3 center=out.positions[i]+out.positions[j]+out.positions[k];
                    if(dot(nn,center)<0)std::swap(j,k);
                    out.indices.push_back(i);out.indices.push_back(j);out.indices.push_back(k);
                };
                emit(a,b,d); emit(a,d,c);
            }
        }
        out.normals.resize(out.positions.size());
        for(size_t i=0;i<out.positions.size();++i)out.normals[i]=normalize(out.positions[i]);
        out.mask.assign(out.positions.size(),0.0f);
        out.faceSetIds.assign(out.indices.size()/3,1u);
        out.buildAdjacency(); out.buildChunks(); out.buildBVH();
        return out;
    }

    void buildAdjacency(){
        const size_t count=positions.size();
        std::vector<std::pair<uint32_t,uint32_t>> edges; edges.reserve(indices.size());
        for(size_t i=0;i+2<indices.size();i+=3){
            uint32_t a=indices[i],b=indices[i+1],c=indices[i+2];
            if(a>=count||b>=count||c>=count)continue;
            edges.emplace_back(a,b);edges.emplace_back(b,a);edges.emplace_back(b,c);
            edges.emplace_back(c,b);edges.emplace_back(c,a);edges.emplace_back(a,c);
        }
        std::sort(edges.begin(),edges.end()); edges.erase(std::unique(edges.begin(),edges.end()),edges.end());
        adjacencyOffsets.assign(count+1,0);
        for(auto e:edges)++adjacencyOffsets[e.first+1];
        for(size_t i=1;i<adjacencyOffsets.size();++i)adjacencyOffsets[i]+=adjacencyOffsets[i-1];
        adjacency.resize(edges.size());
        std::vector<uint32_t> cursor=adjacencyOffsets;
        for(auto e:edges)adjacency[cursor[e.first]++]=e.second;
        std::vector<std::pair<uint32_t,uint32_t>> incident;
        incident.reserve(indices.size());
        for(uint32_t t=0;t<indices.size()/3;t++) for(int k=0;k<3;k++) {
            uint32_t v=indices[t*3+k];
            if(v<count) incident.emplace_back(v,t);
        }
        std::sort(incident.begin(),incident.end());
        faceOffsets.assign(count+1,0);
        for(const auto& e:incident) ++faceOffsets[e.first+1];
        for(size_t i=1;i<faceOffsets.size();++i) faceOffsets[i]+=faceOffsets[i-1];
        vertexTriangles.resize(incident.size());
        std::vector<uint32_t> faceCursor=faceOffsets;
        for(const auto& e:incident) vertexTriangles[faceCursor[e.first]++]=e.second;
        buildFaceAdjacency();
        if(faceSetIds.size()!=indices.size()/3)faceSetIds.assign(indices.size()/3,1u);
    }

    static uint64_t edgeKey(uint32_t a,uint32_t b){
        const uint32_t lo=std::min(a,b),hi=std::max(a,b);
        return (static_cast<uint64_t>(lo)<<32)|hi;
    }

    void buildFaceAdjacency(){
        const size_t triangleCount=indices.size()/3;
        std::vector<FaceEdgeRef> edges;edges.reserve(triangleCount*3);
        for(uint32_t t=0;t<triangleCount;++t){
            const uint32_t a=indices[t*3],b=indices[t*3+1],c=indices[t*3+2];
            if(a>=positions.size()||b>=positions.size()||c>=positions.size())continue;
            edges.push_back({edgeKey(a,b),t});edges.push_back({edgeKey(b,c),t});edges.push_back({edgeKey(c,a),t});
        }
        std::sort(edges.begin(),edges.end(),[](const FaceEdgeRef& a,const FaceEdgeRef& b){
            return a.key==b.key?a.triangle<b.triangle:a.key<b.key;
        });
        std::vector<std::pair<uint32_t,uint32_t>> links;links.reserve(edges.size());
        for(size_t first=0;first<edges.size();){
            size_t last=first+1;while(last<edges.size()&&edges[last].key==edges[first].key)++last;
            if(last-first==2){
                const uint32_t a=edges[first].triangle,b=edges[first+1].triangle;
                if(a!=b){links.emplace_back(a,b);links.emplace_back(b,a);}
            }
            first=last;
        }
        std::sort(links.begin(),links.end());
        triangleAdjacencyOffsets.assign(triangleCount+1,0);
        for(const auto& e:links)++triangleAdjacencyOffsets[e.first+1];
        for(size_t i=1;i<triangleAdjacencyOffsets.size();++i)triangleAdjacencyOffsets[i]+=triangleAdjacencyOffsets[i-1];
        triangleAdjacency.resize(links.size());
        std::vector<uint32_t> cursor=triangleAdjacencyOffsets;
        for(const auto& e:links)triangleAdjacency[cursor[e.first]++]=e.second;
    }

    static Vec3 faceSetPalette(uint32_t id){
        static const Vec3 palette[8]={
            Vec3(0.94f,0.30f,0.24f),Vec3(0.22f,0.62f,0.94f),
            Vec3(0.26f,0.78f,0.48f),Vec3(0.96f,0.68f,0.20f),
            Vec3(0.68f,0.42f,0.90f),Vec3(0.12f,0.78f,0.76f),
            Vec3(0.94f,0.40f,0.68f),Vec3(0.70f,0.76f,0.28f)
        };
        return id==0?Vec3(0.72f,0.76f,0.82f):palette[(id-1u)%8u];
    }

    uint32_t createFaceSet(){
        uint32_t maximum=0;for(uint32_t id:faceSetIds)maximum=std::max(maximum,id);
        activeFaceSet=maximum+1u;if(activeFaceSet==0)activeFaceSet=1;return activeFaceSet;
    }

    size_t faceSetCount()const{
        std::vector<uint32_t> ids=faceSetIds;
        std::sort(ids.begin(),ids.end());ids.erase(std::unique(ids.begin(),ids.end()),ids.end());
        ids.erase(std::remove(ids.begin(),ids.end(),0u),ids.end());return ids.size();
    }

    bool paintFaceSet(uint32_t seed,const Vec3& center,float radius,uint32_t setId){
        const size_t count=indices.size()/3;
        if(count==0||seed>=count||!std::isfinite(radius)||radius<=0.0f)return false;
        if(faceSetIds.size()!=count)faceSetIds.assign(count,1u);
        if(triangleAdjacencyOffsets.size()!=count+1)buildFaceAdjacency();
        radius=std::clamp(radius,0.01f,8.0f);if(setId==0)setId=1;
        std::vector<uint8_t> visited(count,0);
        std::vector<uint32_t> queue;queue.reserve(std::min<size_t>(count,4096));
        queue.push_back(seed);visited[seed]=1;size_t head=0;bool changed=false;
        while(head<queue.size()&&head<60000){
            const uint32_t t=queue[head++];
            const uint32_t a=indices[t*3],b=indices[t*3+1],c=indices[t*3+2];
            if(a>=positions.size()||b>=positions.size()||c>=positions.size())continue;
            const Vec3 centroid=(positions[a]+positions[b]+positions[c])/3.0f;
            const float extent=std::max(length(positions[a]-centroid),
                std::max(length(positions[b]-centroid),length(positions[c]-centroid)));
            if(t!=seed&&length(centroid-center)>radius+extent)continue;
            if(faceSetIds[t]!=setId){faceSetIds[t]=setId;changed=true;}
            if(t+1>=triangleAdjacencyOffsets.size())continue;
            for(uint32_t q=triangleAdjacencyOffsets[t];q<triangleAdjacencyOffsets[t+1];++q){
                const uint32_t next=triangleAdjacency[q];
                if(next>=count||visited[next])continue;
                const uint32_t na=indices[next*3],nb=indices[next*3+1],nc=indices[next*3+2];
                if(na>=positions.size()||nb>=positions.size()||nc>=positions.size())continue;
                const Vec3 nc0=(positions[na]+positions[nb]+positions[nc])/3.0f;
                const float ne=std::max(length(positions[na]-nc0),
                    std::max(length(positions[nb]-nc0),length(positions[nc]-nc0)));
                if(length(nc0-center)<=radius+ne){visited[next]=1;queue.push_back(next);}
            }
        }
        if(changed)for(uint32_t t:queue)if(t<triangleChunk.size()){
            const uint32_t chunk=triangleChunk[t];if(chunk<chunks.size())chunks[chunk].dirty=true;
        }
        return changed;
    }

    void setFaceSetOverlay(bool enabled) {
        if (showFaceSets == enabled) return;
        showFaceSets = enabled;
        for (auto& chunk : chunks) {
            chunk.dirty = true;
        }
    }

    void buildChunks() {
        for (auto& chunk : chunks) {
            chunk.release();
        }
        chunks.clear();
        if(indices.empty())return;
        // Spatial 3D bins keep chunk bounds local; cap at approximately 4k tris.
        struct CellKey { int x,y,z; bool operator==(const CellKey& b)const{return x==b.x&&y==b.y&&z==b.z;} };
        struct CellHash { size_t operator()(const CellKey& k)const{return (uint32_t)k.x*73856093u^(uint32_t)k.y*19349663u^(uint32_t)k.z*83492791u;} };
        std::unordered_map<CellKey,std::vector<uint32_t>,CellHash> bins;
        for(uint32_t t=0;t<indices.size()/3;t++){
            Vec3 c=(positions[indices[t*3]]+positions[indices[t*3+1]]+positions[indices[t*3+2]])/3.0f;
            CellKey key{(int)std::floor((c.x+1.001f)*2.0f),(int)std::floor((c.y+1.001f)*2.0f),(int)std::floor((c.z+1.001f)*2.0f)};
            bins[key].push_back(t);
        }
        triangleChunk.assign(indices.size()/3, std::numeric_limits<uint32_t>::max());
        for(auto& entry:bins){
            auto& list=entry.second;
            for(size_t begin=0;begin<list.size();begin+=4000){
                Chunk chunk; size_t end=std::min(list.size(),begin+4000);
                chunk.triangles.assign(list.begin()+begin,list.begin()+end);
                for(uint32_t t:chunk.triangles)for(int k=0;k<3;k++)chunk.bounds.add(positions[indices[t*3+k]]);
                const uint32_t chunkIndex=static_cast<uint32_t>(chunks.size());
                for(uint32_t t:chunk.triangles) if(t<triangleChunk.size()) triangleChunk[t]=chunkIndex;
                chunks.push_back(std::move(chunk));
            }
        }
        chunkVisitStamp.assign(chunks.size(),0);
        chunkVisitCounter=0;
    }

    void buildBVH(){
        bvh.clear();triangleOrder.resize(indices.size()/3);
        std::iota(triangleOrder.begin(),triangleOrder.end(),0u);
        triangleLeaf.assign(triangleOrder.size(),0);
        if(!triangleOrder.empty())buildNode(0,(uint32_t)triangleOrder.size());
    }
    AABB triangleBounds(uint32_t t)const{AABB b;for(int k=0;k<3;k++)b.add(positions[indices[t*3+k]]);return b;}
    Vec3 triangleCenter(uint32_t t)const{return (positions[indices[t*3]]+positions[indices[t*3+1]]+positions[indices[t*3+2]])/3.0f;}
    int buildNode(uint32_t first,uint32_t count){
        int id=(int)bvh.size();bvh.emplace_back(); AABB bounds,centers;
        for(uint32_t i=first;i<first+count;i++){uint32_t t=triangleOrder[i];bounds.merge(triangleBounds(t));centers.add(triangleCenter(t));}
        bvh[id].bounds=bounds;bvh[id].first=first;bvh[id].count=count;
        if(count<=8) {
            for(uint32_t i=first;i<first+count;i++) triangleLeaf[triangleOrder[i]]=static_cast<uint32_t>(id);
            return id;
        }
        Vec3 e=centers.hi-centers.lo;int axis=(e.y>e.x)?1:0;if((axis==0?e.x:e.y)<e.z)axis=2;
        uint32_t mid=first+count/2;
        auto coord=[&](uint32_t t){Vec3 c=triangleCenter(t);return axis==0?c.x:(axis==1?c.y:c.z);};
        std::nth_element(triangleOrder.begin()+first,triangleOrder.begin()+mid,triangleOrder.begin()+first+count,[&](uint32_t a,uint32_t b){return coord(a)<coord(b);});
        int l=buildNode(first,mid-first),r=buildNode(mid,first+count-mid);
        bvh[id].left=l;bvh[id].right=r;bvh[id].count=0;
        bvh[l].parent=id;bvh[r].parent=id;
        return id;
    }
    void refitBVH(){
        for(int i=(int)bvh.size()-1;i>=0;--i){
            auto& n=bvh[(size_t)i];n.bounds=AABB{};
            if(n.leaf()){for(uint32_t j=n.first;j<n.first+n.count;j++)n.bounds.merge(triangleBounds(triangleOrder[j]));}
            else {n.bounds.merge(bvh[n.left].bounds);n.bounds.merge(bvh[n.right].bounds);}
        }
    }
    void refitBVHForTouchedVertices(const std::vector<uint32_t>& touchedVertices) {
        if (bvh.empty() || touchedVertices.empty()) return;
        if (bvhVisitStamp.size()!=bvh.size()) bvhVisitStamp.assign(bvh.size(),0);
        if (++bvhVisitCounter==0) {
            std::fill(bvhVisitStamp.begin(),bvhVisitStamp.end(),0);
            bvhVisitCounter=1;
        }
        const uint32_t visit=bvhVisitCounter;
        for (uint32_t vertex : touchedVertices) {
            if (faceOffsets.empty() || vertex >= faceOffsets.size() - 1) continue;
            for (uint32_t q=faceOffsets[vertex];q<faceOffsets[vertex+1];++q) {
                const uint32_t triangle=vertexTriangles[q];
                if (triangle >= triangleLeaf.size()) continue;
                int node=static_cast<int>(triangleLeaf[triangle]);
                while (node >= 0 && bvhVisitStamp[static_cast<size_t>(node)]!=visit) {
                    bvhVisitStamp[static_cast<size_t>(node)]=visit;
                    node=bvh[static_cast<size_t>(node)].parent;
                }
            }
        }
        for (int i=static_cast<int>(bvh.size())-1;i>=0;--i) {
            if (bvhVisitStamp[static_cast<size_t>(i)]!=visit) continue;
            BVHNode& node=bvh[static_cast<size_t>(i)];
            node.bounds=AABB{};
            if (node.leaf()) {
                for(uint32_t j=node.first;j<node.first+node.count;j++)
                    node.bounds.merge(triangleBounds(triangleOrder[j]));
            } else {
                node.bounds.merge(bvh[static_cast<size_t>(node.left)].bounds);
                node.bounds.merge(bvh[static_cast<size_t>(node.right)].bounds);
            }
        }
    }
    static bool rayTriangle(const Vec3& o,const Vec3& d,const Vec3& a,const Vec3& b,const Vec3& c,float& t,float& u,float& v){
        Vec3 e1=b-a,e2=c-a,p=cross(d,e2);float det=dot(e1,p);if(std::fabs(det)<1e-8f)return false;
        float inv=1.0f/det;Vec3 s=o-a;u=dot(s,p)*inv;if(u<0||u>1)return false;
        Vec3 q=cross(s,e1);v=dot(d,q)*inv;if(v<0||u+v>1)return false;
        t=dot(e2,q)*inv;return t>0.0001f;
    }
    Hit raycast(const Vec3& origin,const Vec3& direction)const{
        Hit hit;if(bvh.empty())return hit;
        std::array<int,128> stack{};int top=0;stack[top++]=0;float nearest=std::numeric_limits<float>::max();
        while(top){int ni=stack[--top];const auto& node=bvh[(size_t)ni];if(!node.bounds.hit(origin,direction,nearest))continue;
            if(node.leaf())for(uint32_t j=node.first;j<node.first+node.count;j++){
                uint32_t t=triangleOrder[j],a=indices[t*3],b=indices[t*3+1],c=indices[t*3+2];float d,u,v;
                if(rayTriangle(origin,direction,positions[a],positions[b],positions[c],d,u,v)&&d<nearest){
                    nearest=d;hit.found=true;hit.distance=d;hit.point=origin+direction*d;
                    hit.normal=normalize(normals[a]*(1-u-v)+normals[b]*u+normals[c]*v);hit.triangle=t;
                }
            }else{if(top+2<128){stack[top++]=node.left;stack[top++]=node.right;}}
        }return hit;
    }
    struct Brush {
        float radius=0.18f, strength=0.12f, hardness=0.5f, pressure=1.0f;
        int type=0;
        int symmetryAxis=0;
        int radialCount=1;
        bool subtract=false;
        bool dynamicTopology=false;
        float dynamicTopologyDetail=0.20f;
    };

    std::vector<WeightedVertex> grabVertices;
    Vec3 grabLastCenter{};
    bool grabCaptured=false;

    static float smoothStep(float x) {
        x=std::clamp(x,0.0f,1.0f);
        return x*x*(3.0f-2.0f*x);
    }
    static Vec3 rotateRadial(const Vec3& value, int axis, float angle) {
        const float cosine=std::cos(angle), sine=std::sin(angle);
        if(axis==0) return Vec3(value.x,
            value.y*cosine-value.z*sine,
            value.y*sine+value.z*cosine);
        if(axis==1) return Vec3(
            value.x*cosine+value.z*sine,
            value.y,
            -value.x*sine+value.z*cosine);
        return Vec3(
            value.x*cosine-value.y*sine,
            value.x*sine+value.y*cosine,
            value.z);
    }
    static bool sphereIntersects(const AABB& b,const Vec3& p,float r) {
        float dx=std::max(std::max(b.lo.x-p.x,0.0f),p.x-b.hi.x);
        float dy=std::max(std::max(b.lo.y-p.y,0.0f),p.y-b.hi.y);
        float dz=std::max(std::max(b.lo.z-p.z,0.0f),p.z-b.hi.z);
        return dx*dx+dy*dy+dz*dz<=r*r;
    }
    void queryVertices(const Vec3& center,float radius,float hardness,std::vector<WeightedVertex>& out) const {
        out.clear();
        if(bvh.empty()||radius<=0.0f)return;
        if (queryVisitStamp.size()!=positions.size()) queryVisitStamp.assign(positions.size(),0);
        if (++queryVisitCounter==0) {
            std::fill(queryVisitStamp.begin(),queryVisitStamp.end(),0);
            queryVisitCounter=1;
        }
        const uint32_t visit=queryVisitCounter;
        std::array<int,128> stack{};int top=0;stack[top++]=0;
        const float r2=radius*radius;
        while(top) {
            int ni=stack[--top];const BVHNode& node=bvh[(size_t)ni];
            if(!sphereIntersects(node.bounds,center,radius))continue;
            if(node.leaf()) {
                for(uint32_t j=node.first;j<node.first+node.count;j++) {
                    uint32_t t=triangleOrder[j];
                    for(int k=0;k<3;k++) {
                        uint32_t v=indices[t*3+k];if(v>=positions.size()||queryVisitStamp[v]==visit)continue;
                        queryVisitStamp[v]=visit;float d2=dot(positions[v]-center,positions[v]-center);
                        if(d2>r2)continue;
                        float falloff=1.0f-std::sqrt(d2)/radius;
                        float w=std::pow(smoothStep(falloff),1.0f+std::clamp(hardness,0.0f,1.0f)*7.0f);
                        if(w>0.00001f)out.push_back({v,w});
                    }
                }
            } else if(top+2<128) {stack[top++]=node.left;stack[top++]=node.right;}
        }
    }
    void beginStroke() { grabVertices.clear();grabCaptured=false;grabLastCenter=Vec3(); }
    void endStroke() { grabVertices.clear();grabCaptured=false; }

    void queueDynamicTopologyDab(const Vec3& center,float radius,float detail){
        const float r=std::clamp(radius,0.02f,8.0f);
        const Vec3 extent(r,r,r),lo=center-extent,hi=center+extent;
        if(!dynamicTopologyPending){
            dynamicTopologyMin=lo;dynamicTopologyMax=hi;
            dynamicTopologyTargetEdge=r*std::clamp(detail,0.06f,0.75f);
            dynamicTopologyPending=true;
        }else{
            dynamicTopologyMin.x=std::min(dynamicTopologyMin.x,lo.x);
            dynamicTopologyMin.y=std::min(dynamicTopologyMin.y,lo.y);
            dynamicTopologyMin.z=std::min(dynamicTopologyMin.z,lo.z);
            dynamicTopologyMax.x=std::max(dynamicTopologyMax.x,hi.x);
            dynamicTopologyMax.y=std::max(dynamicTopologyMax.y,hi.y);
            dynamicTopologyMax.z=std::max(dynamicTopologyMax.z,hi.z);
            dynamicTopologyTargetEdge=std::min(dynamicTopologyTargetEdge,
                r*std::clamp(detail,0.06f,0.75f));
        }
    }

    bool runQueuedDynamicTopology(){
        if(!dynamicTopologyPending)return false;
        const Vec3 lo=dynamicTopologyMin,hi=dynamicTopologyMax;
        const float target=dynamicTopologyTargetEdge;
        dynamicTopologyPending=false;
        dynamicTopologyMin=Vec3(std::numeric_limits<float>::max(),
                                std::numeric_limits<float>::max(),
                                std::numeric_limits<float>::max());
        dynamicTopologyMax=Vec3(-std::numeric_limits<float>::max(),
                                -std::numeric_limits<float>::max(),
                                -std::numeric_limits<float>::max());
        return dynamicTopologyRemesh((lo+hi)*0.5f,length(hi-lo)*0.5f,target);
    }

    bool dynamicTopologyRemesh(const Vec3& center,float regionRadius,float targetEdge,
                               size_t maxTriangles=220000){
        try{
            const size_t triangleCount=indices.size()/3;
            if(positions.size()<3||triangleCount==0||triangleCount>maxTriangles||
               positions.size()>180000||indices.size()%3!=0)return false;
            targetEdge=std::clamp(targetEdge,0.005f,2.0f);
            regionRadius=std::clamp(regionRadius,0.02f,12.0f);
            if(faceSetIds.size()!=triangleCount)faceSetIds.assign(triangleCount,1u);

            SculptMesh split;
            split.positions=positions;
            split.mask=mask.size()==positions.size()?mask:std::vector<float>(positions.size(),0.0f);
            std::unordered_map<uint64_t,uint32_t> midpoints;
            midpoints.reserve(indices.size()/2);
            auto needsSplit=[&](uint32_t a,uint32_t b){
                const float len=length(positions[a]-positions[b]);
                return len>targetEdge*1.65f&&
                    length((positions[a]+positions[b])*0.5f-center)<=regionRadius+len*0.5f;
            };
            auto midpoint=[&](uint32_t a,uint32_t b)->uint32_t{
                const uint64_t key=edgeKey(a,b);
                auto found=midpoints.find(key);if(found!=midpoints.end())return found->second;
                const uint32_t id=static_cast<uint32_t>(split.positions.size());
                split.positions.push_back((positions[a]+positions[b])*0.5f);
                split.mask.push_back((split.mask[a]+split.mask[b])*0.5f);
                midpoints.emplace(key,id);return id;
            };
            std::vector<uint32_t> outIndices,outFaceSets;
            outIndices.reserve(indices.size()*2);outFaceSets.reserve(triangleCount*2);
            for(uint32_t t=0;t<triangleCount;++t){
                const uint32_t a=indices[t*3],b=indices[t*3+1],c=indices[t*3+2];
                if(a>=positions.size()||b>=positions.size()||c>=positions.size())return false;
                const bool sab=needsSplit(a,b),sbc=needsSplit(b,c),sca=needsSplit(c,a);
                if(!sab&&!sbc&&!sca){
                    outIndices.insert(outIndices.end(),{a,b,c});outFaceSets.push_back(faceSetIds[t]);continue;
                }
                std::vector<uint32_t> boundary;boundary.reserve(6);
                boundary.push_back(a);if(sab)boundary.push_back(midpoint(a,b));
                boundary.push_back(b);if(sbc)boundary.push_back(midpoint(b,c));
                boundary.push_back(c);if(sca)boundary.push_back(midpoint(c,a));
                const uint32_t centroid=static_cast<uint32_t>(split.positions.size());
                split.positions.push_back((positions[a]+positions[b]+positions[c])/3.0f);
                split.mask.push_back((split.mask[a]+split.mask[b]+split.mask[c])/3.0f);
                for(size_t q=0;q<boundary.size();++q){
                    const uint32_t u=boundary[q],v=boundary[(q+1)%boundary.size()];
                    if(length(cross(split.positions[u]-split.positions[centroid],
                                    split.positions[v]-split.positions[centroid]))<1e-10f)continue;
                    outIndices.insert(outIndices.end(),{centroid,u,v});
                    outFaceSets.push_back(faceSetIds[t]);
                }
                if(outIndices.size()/3>maxTriangles||split.positions.size()>240000)return false;
            }
            const bool didSplit=!midpoints.empty();
            split.indices=std::move(outIndices);split.faceSetIds=std::move(outFaceSets);
            split.buildAdjacency();

            // Collapse only short, two-face edges satisfying the manifold link condition.
            struct Candidate{uint32_t a,b;float length;};
            std::vector<Candidate> candidates;
            std::unordered_map<uint64_t,uint8_t> edgeUse;
            std::unordered_map<uint64_t,uint32_t> edgeFirstSet;
            std::unordered_map<uint64_t,uint8_t> edgeSetBoundary;
            edgeUse.reserve(split.indices.size());edgeFirstSet.reserve(split.indices.size());
            for(size_t i=0;i+2<split.indices.size();i+=3){
                const uint32_t a=split.indices[i],b=split.indices[i+1],c=split.indices[i+2];
                const uint32_t setId=split.faceSetIds[i/3];
                uint64_t keys[3]={edgeKey(a,b),edgeKey(b,c),edgeKey(c,a)};
                for(uint64_t key:keys){
                    uint8_t& count=edgeUse[key];if(count<255)++count;
                    auto first=edgeFirstSet.emplace(key,setId);
                    if(!first.second&&first.first->second!=setId)edgeSetBoundary[key]=1;
                }
            }
            for(uint32_t a=0;a<split.positions.size();++a){
                for(uint32_t q=split.adjacencyOffsets[a];q<split.adjacencyOffsets[a+1];++q){
                    const uint32_t b=split.adjacency[q];if(b<=a)continue;
                    const float len=length(split.positions[a]-split.positions[b]);
                    const uint64_t key=edgeKey(a,b);
                    if(len<targetEdge*0.28f&&edgeUse[key]==2&&!edgeSetBoundary[key]&&
                       length((split.positions[a]+split.positions[b])*0.5f-center)<=regionRadius)
                        candidates.push_back({a,b,len});
                }
            }
            std::sort(candidates.begin(),candidates.end(),[](const Candidate& a,const Candidate& b){
                return a.length<b.length;
            });
            std::vector<uint8_t> used(split.positions.size(),0);
            std::vector<uint32_t> collapseTo(split.positions.size());
            std::iota(collapseTo.begin(),collapseTo.end(),0u);
            bool didCollapse=false;
            for(const Candidate& candidate:candidates){
                const uint32_t a=candidate.a,b=candidate.b;
                if(used[a]||used[b])continue;
                const uint32_t da=split.adjacencyOffsets[a+1]-split.adjacencyOffsets[a];
                const uint32_t db=split.adjacencyOffsets[b+1]-split.adjacencyOffsets[b];
                if(da<4||db<4)continue;
                uint32_t common=0;
                for(uint32_t qa=split.adjacencyOffsets[a];qa<split.adjacencyOffsets[a+1];++qa){
                    const uint32_t na=split.adjacency[qa];if(na==b)continue;
                    for(uint32_t qb=split.adjacencyOffsets[b];qb<split.adjacencyOffsets[b+1];++qb)
                        if(split.adjacency[qb]==na){++common;break;}
                }
                if(common!=2)continue;
                const Vec3 merged=(split.positions[a]+split.positions[b])*0.5f;
                std::vector<uint32_t> incident;
                for(uint32_t q=split.faceOffsets[a];q<split.faceOffsets[a+1];++q)
                    incident.push_back(split.vertexTriangles[q]);
                for(uint32_t q=split.faceOffsets[b];q<split.faceOffsets[b+1];++q)
                    incident.push_back(split.vertexTriangles[q]);
                std::sort(incident.begin(),incident.end());
                incident.erase(std::unique(incident.begin(),incident.end()),incident.end());
                bool safe=true;
                for(uint32_t tri:incident){
                    const uint32_t ia=split.indices[tri*3],ib=split.indices[tri*3+1],ic=split.indices[tri*3+2];
                    if((ia==a||ia==b)&&(ib==a||ib==b))continue;
                    if((ib==a||ib==b)&&(ic==a||ic==b))continue;
                    if((ic==a||ic==b)&&(ia==a||ia==b))continue;
                    auto moved=[&](uint32_t v){return (v==a||v==b)?merged:split.positions[v];};
                    const Vec3 oldN=cross(split.positions[ib]-split.positions[ia],split.positions[ic]-split.positions[ia]);
                    const Vec3 newN=cross(moved(ib)-moved(ia),moved(ic)-moved(ia));
                    const float oldL=length(oldN),newL=length(newN);
                    if(newL<1e-9f||dot(oldN,newN)<oldL*newL*0.08f){safe=false;break;}
                }
                if(!safe)continue;
                split.positions[a]=merged;
                split.mask[a]=(split.mask[a]+split.mask[b])*0.5f;
                collapseTo[b]=a;used[a]=used[b]=1;didCollapse=true;
            }

            if(!didSplit&&!didCollapse)return false;
            SculptMesh rebuilt;
            if(didCollapse){
                std::vector<uint8_t> vertexUsed(split.positions.size(),0);
                std::vector<uint32_t> remap(split.positions.size(),std::numeric_limits<uint32_t>::max());
                std::vector<uint32_t> tempIndices,tempSets;
                tempIndices.reserve(split.indices.size());tempSets.reserve(split.faceSetIds.size());
                for(size_t i=0;i+2<split.indices.size();i+=3){
                    const uint32_t a=collapseTo[split.indices[i]],b=collapseTo[split.indices[i+1]],
                                   c=collapseTo[split.indices[i+2]];
                    if(a==b||b==c||c==a)continue;
                    tempIndices.insert(tempIndices.end(),{a,b,c});
                    tempSets.push_back(split.faceSetIds[i/3]);
                    vertexUsed[a]=vertexUsed[b]=vertexUsed[c]=1;
                }
                for(uint32_t old=0;old<vertexUsed.size();++old)if(vertexUsed[old]){
                    remap[old]=static_cast<uint32_t>(rebuilt.positions.size());
                    rebuilt.positions.push_back(split.positions[old]);
                    rebuilt.mask.push_back(split.mask[old]);
                }
                rebuilt.indices.reserve(tempIndices.size());
                for(uint32_t index:tempIndices)rebuilt.indices.push_back(remap[index]);
                rebuilt.faceSetIds=std::move(tempSets);
            }else{
                rebuilt.positions=std::move(split.positions);rebuilt.mask=std::move(split.mask);
                rebuilt.indices=std::move(split.indices);rebuilt.faceSetIds=std::move(split.faceSetIds);
            }
            if(rebuilt.positions.size()<3||rebuilt.positions.size()>180000||
               rebuilt.indices.empty()||rebuilt.indices.size()/3>maxTriangles)return false;
            for(uint32_t v:rebuilt.indices)if(v>=rebuilt.positions.size())return false;
            rebuilt.activeFaceSet=activeFaceSet;rebuilt.showFaceSets=showFaceSets;
            rebuilt.multiresLevels.clear();rebuilt.activeMultiresLevel=0;
            rebuilt.recalculateNormals();rebuilt.buildAdjacency();rebuilt.buildChunks();rebuilt.buildBVH();
            *this=std::move(rebuilt);
            return true;
        }catch(...){return false;}
    }

    bool applyDab(const Vec3& center,const Vec3& hitNormal,const Vec3& dragDelta,const Brush& input) {
        if(positions.empty()||indices.empty())return false;
        Brush b=input;
        b.radius=std::clamp(b.radius,0.02f,8.0f);
        b.strength=std::clamp(b.strength,0.0f,1.0f);
        b.hardness=std::clamp(b.hardness,0.0f,1.0f);
        b.pressure=std::clamp(b.pressure,0.0f,1.0f);
        if(b.strength<=0.0f||b.pressure<=0.0f)return false;
        auto applyOne=[&](const Vec3& c,const Vec3& hn,const Vec3& movement)->bool {
            affectedScratch.clear();
            queryVertices(c,b.radius,b.hardness,affectedScratch);
            if(affectedScratch.empty())return false;
            const std::vector<WeightedVertex>& affected=affectedScratch;
            Vec3 averageNormal,averagePosition;
            float totalWeight=0.0f;
            for(const auto& item:affected) {
                averageNormal=averageNormal+normals[item.index]*item.weight;
                averagePosition=averagePosition+positions[item.index]*item.weight;
                totalWeight+=item.weight;
            }
            averageNormal=normalize(averageNormal);
            if(length(averageNormal)<0.0001f)averageNormal=normalize(hn);
            if(totalWeight>0.0001f)averagePosition=averagePosition/totalWeight;else averagePosition=c;
            const float signedStrength=b.strength*b.pressure*(b.subtract?-1.0f:1.0f);
            const Vec3 strokeMovement=b.subtract?movement*(-1.0f):movement;
            bool changed=false;
            if(b.type==2) {
                if(!grabCaptured) {
                    grabVertices=affected;grabLastCenter=c;grabCaptured=true;
                }
                if(length(movement)>1e-7f) {
                    for(const auto& item:grabVertices) {
                        float protection=1.0f-std::clamp(mask[item.index],0.0f,1.0f);
                        Vec3 move=strokeMovement;
                        if(item.radialCopy>0) {
                            const int radialAxis=b.symmetryAxis>=0?b.symmetryAxis:1;
                            const float angle=6.2831853071795864769f*
                                    static_cast<float>(item.radialCopy)/
                                    static_cast<float>(std::max(1,b.radialCount));
                            move=rotateRadial(move,radialAxis,angle);
                        }
                        if(item.mirrored) {
                            if(b.symmetryAxis==0)move.x=-move.x;
                            if(b.symmetryAxis==1)move.y=-move.y;
                            if(b.symmetryAxis==2)move.z=-move.z;
                        }
                        Vec3 delta=move*(item.weight*protection);
                        if(length(delta)>1e-7f){positions[item.index]=positions[item.index]+delta;changed=true;}
                    }
                }
                grabLastCenter=c;
            } else {
                // Smooth uses a stable Jacobi snapshot: every vertex reads the same
                // pre-dab surface, avoiding directional bias and lumpy sequential updates.
                // Precompute one-ring averages before any vertex is changed.
                // This preserves Jacobi-style smoothing without copying the entire mesh
                // for every finger-movement dab.
                if (b.type==1 || b.type==19 || b.type==24) {
                    neighborAverageScratch.resize(affected.size());
                    for (size_t k=0;k<affected.size();++k) {
                        const uint32_t vertex=affected[k].index;
                        Vec3 sum; uint32_t count=0;
                        for(uint32_t q=adjacencyOffsets[vertex];q<adjacencyOffsets[vertex+1];++q) {
                            const uint32_t neighbor=adjacency[q];
                            if(neighbor<positions.size()){sum=sum+positions[neighbor];++count;}
                        }
                        neighborAverageScratch[k]=count?sum/(float)count:positions[vertex];
                    }
                }
                for(size_t affectedIndex=0;affectedIndex<affected.size();++affectedIndex) {
                    const auto& item=affected[affectedIndex];
                    uint32_t i=item.index;float w=item.weight;
                    float protection=1.0f-std::clamp(mask[i],0.0f,1.0f);
                    Vec3 p=positions[i],ownNormal=normalize(normals[i]);
                    if(b.type==7 || b.type==11) {
                        const float before=mask[i];
                        const float direction=b.type==7
                                ? (b.subtract ? -1.0f : 1.0f)
                                : (b.subtract ? 1.0f : -1.0f);
                        mask[i]=std::clamp(before+direction*b.strength*b.pressure*w,0.0f,1.0f);
                        if(mask[i]!=before) {
                            changed=true;
                            // Mask overlays are uploaded through the per-chunk sculpt buffers too.
                            // Their geometry bounds stay unchanged; only the color attribute is dirty.
                            if(i+1<faceOffsets.size()) {
                                for(uint32_t q=faceOffsets[i];q<faceOffsets[i+1];++q) {
                                    const uint32_t tri=vertexTriangles[q];
                                    if(tri<triangleChunk.size()) {
                                        const uint32_t chunkIndex=triangleChunk[tri];
                                        if(chunkIndex<chunks.size()) chunks[chunkIndex].dirty=true;
                                    }
                                }
                            }
                        }
                        continue;
                    }
                    if(protection<=0.0f)continue;
                    const float amount=signedStrength*w*protection;
                    switch(b.type) {
                        case 0: p=p+averageNormal*(amount*b.radius*0.45f);break;
                        case 1: {
                            const Vec3 avg=neighborAverageScratch[affectedIndex];
                            const float relax=std::clamp(amount*0.85f,-0.85f,0.85f);
                            p=p+(avg-p)*relax;
                            break;
                        }
                        case 3: p=p+ownNormal*(amount*b.radius*0.45f);break;
                        case 4: {
                            Vec3 lineStart=c-movement;
                            Vec3 axis=c-lineStart;float den=dot(axis,axis);
                            Vec3 closest=den>1e-8f?lineStart+axis*std::clamp(dot(p-lineStart,axis)/den,0.0f,1.0f):c;
                            p=p+normalize(closest-p)*(amount*b.radius*0.45f);break;
                        }
                        case 5: p=p-averageNormal*(dot(p-averagePosition,averageNormal)*amount);break;
                        case 6: {
                            p=p-averageNormal*(amount*b.radius*0.1f);
                            p=p+normalize(c-p)*(amount*b.radius*0.08f);break;
                        }
                        case 8: {
                            p=p-averageNormal*(dot(p-c,averageNormal)*amount);
                            p=p+averageNormal*(amount*b.radius*0.45f);break;
                        }
                        case 9: p=p-averageNormal*(dot(p-averagePosition,averageNormal)*amount);break;
                        case 10: {
                            // Layer builds toward a consistent stroke depth instead of
                            // repeatedly inflating every dab without a height reference.
                            float height=std::max(0.0f,dot(c-p,averageNormal));
                            p=p+averageNormal*(std::clamp(height+b.radius*0.12f,0.0f,b.radius*0.45f)*amount);
                            break;
                        }
                        case 12: { // Blob: rounded, stronger radial volume.
                            Vec3 radial=normalize(p-c);
                            p=p+(ownNormal*0.65f+radial*0.35f)*(amount*b.radius*0.72f);
                            break;
                        }
                        case 13: { // Clay Strips: raised flattened strip.
                            float band=std::max(0.0f,1.0f-std::fabs(dot(p-c,normalize(cross(averageNormal,strokeMovement+Vec3(0.001f,0.0f,0.0f)))))/std::max(0.02f,b.radius*0.35f));
                            p=p+averageNormal*(amount*b.radius*0.55f*std::max(w,band*0.45f));
                            break;
                        }
                        case 14: { // Elastic Deform: combines drag and soft spring response.
                            p=p+strokeMovement*(w*0.72f)+ownNormal*(amount*b.radius*0.18f);
                            break;
                        }
                        case 15: { // Snake Hook: pull a tapered trail behind the cursor.
                            p=p+strokeMovement*(w*w*1.35f)+averageNormal*(amount*b.radius*0.12f);
                            break;
                        }
                        case 16: { // Thumb: smear along the stroke with gentle pressure.
                            p=p+strokeMovement*(w*0.8f)-ownNormal*(amount*b.radius*0.08f);
                            break;
                        }
                        case 17: { // Pose: broad weighted bend driven by stroke motion.
                            Vec3 pivot=c-strokeMovement;
                            Vec3 arm=p-pivot;
                            p=p+strokeMovement*(w*0.9f)+cross(averageNormal,arm)*(amount*0.12f);
                            break;
                        }
                        case 18: { // Boundary: emphasize edge vertices, retain a safe fallback.
                            bool edge=adjacencyOffsets[i+1]-adjacencyOffsets[i] < 5;
                            float edgeWeight=edge?1.0f:0.25f;
                            p=p+ownNormal*(amount*b.radius*0.42f*edgeWeight);
                            break;
                        }
                        case 19: { // Slide Relax: blend toward a stable tangent-plane neighbor average.
                            const Vec3 avg=neighborAverageScratch[affectedIndex];
                            const Vec3 tangent=(avg-p)-ownNormal*dot(avg-p,ownNormal);
                            p=p+tangent*std::clamp(amount*1.8f,-0.8f,0.8f);
                            break;
                        }
                        case 20: { // Multiplane Scrape: project against a slightly varied plane.
                            Vec3 side=normalize(cross(averageNormal,normalize(strokeMovement+Vec3(0.0001f,0.0f,0.0f))));
                            Vec3 planeNormal=normalize(averageNormal+side*0.28f);
                            p=p-planeNormal*(dot(p-averagePosition,planeNormal)*amount);
                            break;
                        }
                        case 21: { // Fill: raise only points below the local surface.
                            float depth=dot(averagePosition-p,averageNormal);
                            if(depth>0.0f)p=p+averageNormal*(std::min(depth,b.radius*0.22f)*amount*2.0f);
                            break;
                        }
                        case 22: { // Deepen: carve a narrow center-weighted groove.
                            float centerWeight=w*w;
                            p=p-averageNormal*(amount*b.radius*0.5f*centerWeight);
                            break;
                        }
                        case 23: { // Nudge: translate local vertices along the stroke.
                            p=p+strokeMovement*(w*0.95f);
                            break;
                        }
                        case 24: { // Simplify: stronger local relaxation.
                            const Vec3 avg=neighborAverageScratch[affectedIndex];
                            p=p+(avg-p)*std::clamp(amount*2.5f,-0.75f,0.75f);
                            break;
                        }
                    }
                    if(length(p-positions[i])>1e-7f){positions[i]=p;changed=true;}
                }
            }
            if(changed&&b.type!=7&&b.type!=11) {
                if (touchedVisitStamp.size()!=positions.size()) touchedVisitStamp.assign(positions.size(),0);
                if (++touchedVisitCounter==0) {
                    std::fill(touchedVisitStamp.begin(),touchedVisitStamp.end(),0);
                    touchedVisitCounter=1;
                }
                const uint32_t touchedVisit=touchedVisitCounter;
                touchedVerticesScratch.clear();
                auto markTouched=[&](uint32_t vertex) {
                    if(vertex>=positions.size()||touchedVisitStamp[vertex]==touchedVisit)return;
                    touchedVisitStamp[vertex]=touchedVisit;
                    touchedVerticesScratch.push_back(vertex);
                };
                const std::vector<WeightedVertex>& changedVertices=(b.type==2)?grabVertices:affected;
                for(const auto& item:changedVertices) {
                    markTouched(item.index);
                    for(uint32_t k=adjacencyOffsets[item.index];k<adjacencyOffsets[item.index+1];k++)
                        markTouched(adjacency[k]);
                }
                for(uint32_t vertex:touchedVerticesScratch) {
                    Vec3 sum;
                    for(uint32_t q=faceOffsets[vertex];q<faceOffsets[vertex+1];q++) {
                        const uint32_t tri=vertexTriangles[q],a=indices[tri*3],bb=indices[tri*3+1],cc=indices[tri*3+2];
                        sum=sum+cross(positions[bb]-positions[a],positions[cc]-positions[a]);
                    }
                    if(length(sum)>1e-8f)normals[vertex]=normalize(sum);
                }
                refitBVHForTouchedVertices(touchedVerticesScratch);

                if(chunkVisitStamp.size()!=chunks.size())chunkVisitStamp.assign(chunks.size(),0);
                if(++chunkVisitCounter==0){std::fill(chunkVisitStamp.begin(),chunkVisitStamp.end(),0);chunkVisitCounter=1;}
                const uint32_t chunkVisit=chunkVisitCounter;
                dirtyChunksScratch.clear();
                for(uint32_t vertex:touchedVerticesScratch) {
                    for(uint32_t q=faceOffsets[vertex];q<faceOffsets[vertex+1];q++) {
                        const uint32_t tri=vertexTriangles[q];
                        if(tri>=triangleChunk.size())continue;
                        const uint32_t chunkIndex=triangleChunk[tri];
                        if(chunkIndex>=chunks.size()||chunkVisitStamp[chunkIndex]==chunkVisit)continue;
                        chunkVisitStamp[chunkIndex]=chunkVisit;
                        dirtyChunksScratch.push_back(chunkIndex);
                    }
                }
                for(uint32_t chunkIndex:dirtyChunksScratch) {
                    Chunk& chunk=chunks[chunkIndex];
                    chunk.dirty=true;
                    chunk.bounds=AABB{};
                    for(uint32_t tri:chunk.triangles)
                        for(int k=0;k<3;k++)chunk.bounds.add(positions[indices[tri*3+k]]);
                }
            }
            return changed;
        };
        bool wasGrabCaptured=grabCaptured;
        bool changed=applyOne(center,hitNormal,dragDelta);
        if(b.symmetryAxis>=0&&b.symmetryAxis<=2) {
            Vec3 mirrored=center,mirroredNormal=hitNormal,mirroredDelta=dragDelta;
            if(b.symmetryAxis==0){mirrored.x=-mirrored.x;mirroredNormal.x=-mirroredNormal.x;mirroredDelta.x=-mirroredDelta.x;}
            if(b.symmetryAxis==1){mirrored.y=-mirrored.y;mirroredNormal.y=-mirrored.y;mirroredDelta.y=-mirroredDelta.y;}
            if(b.symmetryAxis==2){mirrored.z=-mirrored.z;mirroredNormal.z=-mirroredNormal.z;mirroredDelta.z=-mirroredDelta.z;}
            if(length(mirrored-center)>0.0001f) {
                if(b.type==2) {
                    if(!wasGrabCaptured) {
                        std::vector<WeightedVertex> mirroredAffected;
                        queryVertices(mirrored,b.radius,b.hardness,mirroredAffected);
                        for(const auto& item:mirroredAffected) {
                            bool exists=false;
                            for(const auto& oldItem:grabVertices)if(oldItem.index==item.index){exists=true;break;}
                            if(!exists){WeightedVertex mirroredItem=item;mirroredItem.mirrored=true;grabVertices.push_back(mirroredItem);}
                        }
                        grabCaptured=true;grabLastCenter=center;
                    }
                } else changed=applyOne(mirrored,mirroredNormal,mirroredDelta)||changed;
            }
        }

        // Radial copies are evaluated in sculpt-local space. Non-Grab brushes can
        // directly apply each rotated dab; Grab stores each copy's vertex set once
        // and rotates subsequent drag deltas into that copy's local orientation.
        const int radialCount=std::clamp(b.radialCount,1,12);
        if(radialCount>1) {
            const int radialAxis=b.symmetryAxis>=0?b.symmetryAxis:1;
            for(int copy=1;copy<radialCount;++copy) {
                const float angle=6.2831853071795864769f*
                        static_cast<float>(copy)/static_cast<float>(radialCount);
                const Vec3 radialCenter=rotateRadial(center,radialAxis,angle);
                if(length(radialCenter-center)<b.radius*0.15f) continue;
                const Vec3 radialNormal=normalize(rotateRadial(hitNormal,radialAxis,angle));
                const Vec3 radialDelta=rotateRadial(dragDelta,radialAxis,angle);
                Vec3 mirroredRadialCenter=radialCenter;
                Vec3 mirroredRadialNormal=radialNormal;
                Vec3 mirroredRadialDelta=radialDelta;
                if(b.symmetryAxis==0) {
                    mirroredRadialCenter.x=-mirroredRadialCenter.x;
                    mirroredRadialNormal.x=-mirroredRadialNormal.x;
                    mirroredRadialDelta.x=-mirroredRadialDelta.x;
                } else if(b.symmetryAxis==1) {
                    mirroredRadialCenter.y=-mirroredRadialCenter.y;
                    mirroredRadialNormal.y=-mirroredRadialNormal.y;
                    mirroredRadialDelta.y=-mirroredRadialDelta.y;
                } else if(b.symmetryAxis==2) {
                    mirroredRadialCenter.z=-mirroredRadialCenter.z;
                    mirroredRadialNormal.z=-mirroredRadialNormal.z;
                    mirroredRadialDelta.z=-mirroredRadialDelta.z;
                }
                if(b.type==2) {
                    if(!wasGrabCaptured) {
                        auto captureRadialCopy=[&](const Vec3& copyCenter,bool mirroredCopy) {
                            std::vector<WeightedVertex> radialAffected;
                            queryVertices(copyCenter,b.radius,b.hardness,radialAffected);
                            for(const auto& item:radialAffected) {
                                bool exists=false;
                                for(const auto& oldItem:grabVertices)
                                    if(oldItem.index==item.index){exists=true;break;}
                                if(!exists) {
                                    WeightedVertex radialItem=item;
                                    radialItem.radialCopy=copy;
                                    radialItem.mirrored=mirroredCopy;
                                    grabVertices.push_back(radialItem);
                                }
                            }
                        };
                        captureRadialCopy(radialCenter,false);
                        if(b.symmetryAxis>=0&&b.symmetryAxis<=2 &&
                           length(mirroredRadialCenter-radialCenter)>0.0001f)
                            captureRadialCopy(mirroredRadialCenter,true);
                    }
                } else {
                    changed=applyOne(radialCenter,radialNormal,radialDelta)||changed;
                    if(b.symmetryAxis>=0&&b.symmetryAxis<=2 &&
                       length(mirroredRadialCenter-radialCenter)>0.0001f)
                        changed=applyOne(mirroredRadialCenter,mirroredRadialNormal,
                                         mirroredRadialDelta)||changed;
                }
            }
        }
        if(changed&&b.dynamicTopology&&b.type!=7&&b.type!=11)
            queueDynamicTopologyDab(center,b.radius,b.dynamicTopologyDetail);
        return changed;
    }

    static bool triangleBoxOverlap(const Vec3& a,const Vec3& b,const Vec3& c,
                                   const Vec3& center,const Vec3& half) {
        const Vec3 v0=a-center, v1=b-center, v2=c-center;
        const Vec3 edges[3]={v1-v0,v2-v1,v0-v2};
        auto axisOverlap=[&](const Vec3& axis) {
            const float axisLength2=dot(axis,axis);
            if(axisLength2<1e-12f)return true;
            const float p0=dot(v0,axis),p1=dot(v1,axis),p2=dot(v2,axis);
            const float minimum=std::min(p0,std::min(p1,p2));
            const float maximum=std::max(p0,std::max(p1,p2));
            const float radius=half.x*std::fabs(axis.x)+
                    half.y*std::fabs(axis.y)+half.z*std::fabs(axis.z);
            return minimum<=radius+1e-6f && maximum>=-radius-1e-6f;
        };
        if(!axisOverlap(Vec3(1,0,0))||!axisOverlap(Vec3(0,1,0))||
           !axisOverlap(Vec3(0,0,1)))return false;
        const Vec3 normal=cross(edges[0],edges[1]);
        if(!axisOverlap(normal))return false;
        const Vec3 boxAxes[3]={Vec3(1,0,0),Vec3(0,1,0),Vec3(0,0,1)};
        for(const Vec3& edge:edges)
            for(const Vec3& boxAxis:boxAxes)
                if(!axisOverlap(cross(edge,boxAxis)))return false;
        return true;
    }

    // Uniform voxel remeshing: conservative triangle voxelization, exterior
    // flood-fill, interior classification, and welded boundary extraction.
    // All topology and mask changes are built in temporary buffers first.
    bool voxelRemesh(int requestedResolution=64,size_t maxCells=1400000) {
        const size_t oldTriangleCount=indices.size()/3;
        if(positions.size()<3||oldTriangleCount==0||oldTriangleCount>300000||
           positions.size()>180000||mask.size()!=positions.size())return false;

        Vec3 boundsMin(std::numeric_limits<float>::max(),
                       std::numeric_limits<float>::max(),
                       std::numeric_limits<float>::max());
        Vec3 boundsMax(-std::numeric_limits<float>::max(),
                       -std::numeric_limits<float>::max(),
                       -std::numeric_limits<float>::max());
        for(const Vec3& p:positions) {
            if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z))return false;
            boundsMin.x=std::min(boundsMin.x,p.x);boundsMin.y=std::min(boundsMin.y,p.y);boundsMin.z=std::min(boundsMin.z,p.z);
            boundsMax.x=std::max(boundsMax.x,p.x);boundsMax.y=std::max(boundsMax.y,p.y);boundsMax.z=std::max(boundsMax.z,p.z);
        }
        const Vec3 extent=boundsMax-boundsMin;
        const float maximumExtent=std::max(extent.x,std::max(extent.y,extent.z));
        const int resolution=std::clamp(requestedResolution,24,96);
        if(!std::isfinite(maximumExtent)||maximumExtent<1e-5f)return false;
        const float voxelSize=maximumExtent/static_cast<float>(resolution);
        if(!std::isfinite(voxelSize)||voxelSize<1e-6f)return false;

        const Vec3 origin=boundsMin-Vec3(voxelSize*2.0f,voxelSize*2.0f,voxelSize*2.0f);
        const int nx=std::max(4,static_cast<int>(std::ceil(extent.x/voxelSize))+4);
        const int ny=std::max(4,static_cast<int>(std::ceil(extent.y/voxelSize))+4);
        const int nz=std::max(4,static_cast<int>(std::ceil(extent.z/voxelSize))+4);
        const uint64_t cellCount64=static_cast<uint64_t>(nx)*static_cast<uint64_t>(ny)*static_cast<uint64_t>(nz);
        if(cellCount64>maxCells||cellCount64>std::numeric_limits<uint32_t>::max())return false;
        const size_t cellCount=static_cast<size_t>(cellCount64);
        auto cellIndex=[&](int x,int y,int z)->size_t {
            return (static_cast<size_t>(z)*static_cast<size_t>(ny)+static_cast<size_t>(y))*
                    static_cast<size_t>(nx)+static_cast<size_t>(x);
        };
        auto gridCoord=[&](const Vec3& p,int axis)->int {
            const float value=axis==0?p.x-origin.x:axis==1?p.y-origin.y:p.z-origin.z;
            const int dimension=axis==0?nx:axis==1?ny:nz;
            return std::clamp(static_cast<int>(std::floor(value/voxelSize)),0,dimension-1);
        };

        std::vector<uint8_t> solid(cellCount,0);
        const Vec3 half(voxelSize*0.5f,voxelSize*0.5f,voxelSize*0.5f);
        for(size_t t=0;t<oldTriangleCount;++t) {
            const uint32_t ia=indices[t*3],ib=indices[t*3+1],ic=indices[t*3+2];
            if(ia>=positions.size()||ib>=positions.size()||ic>=positions.size())return false;
            const Vec3& a=positions[ia];const Vec3& b=positions[ib];const Vec3& d=positions[ic];
            const int minX=std::max(0,std::min(gridCoord(a,0),std::min(gridCoord(b,0),gridCoord(d,0)))-1);
            const int minY=std::max(0,std::min(gridCoord(a,1),std::min(gridCoord(b,1),gridCoord(d,1)))-1);
            const int minZ=std::max(0,std::min(gridCoord(a,2),std::min(gridCoord(b,2),gridCoord(d,2)))-1);
            const int maxX=std::min(nx-1,std::max(gridCoord(a,0),std::max(gridCoord(b,0),gridCoord(d,0)))+1);
            const int maxY=std::min(ny-1,std::max(gridCoord(a,1),std::max(gridCoord(b,1),gridCoord(d,1)))+1);
            const int maxZ=std::min(nz-1,std::max(gridCoord(a,2),std::max(gridCoord(b,2),gridCoord(d,2)))+1);
            for(int z=minZ;z<=maxZ;++z)for(int y=minY;y<=maxY;++y)for(int x=minX;x<=maxX;++x) {
                const Vec3 center=origin+Vec3((x+0.5f)*voxelSize,
                                              (y+0.5f)*voxelSize,
                                              (z+0.5f)*voxelSize);
                if(triangleBoxOverlap(a,b,d,center,half))solid[cellIndex(x,y,z)]=1;
            }
        }

        // Empty cells reachable from the grid boundary are exterior. Empty cells
        // not reached by this flood are enclosed interior and become solid.
        std::vector<uint8_t> exterior(cellCount,0);
        std::vector<uint32_t> queue;
        queue.reserve(cellCount/8);
        auto enqueueExterior=[&](int x,int y,int z) {
            const size_t id=cellIndex(x,y,z);
            if(!solid[id]&&!exterior[id]) {
                exterior[id]=1;
                queue.push_back(static_cast<uint32_t>(id));
            }
        };
        for(int z=0;z<nz;++z)for(int y=0;y<ny;++y) {
            enqueueExterior(0,y,z);enqueueExterior(nx-1,y,z);
        }
        for(int z=0;z<nz;++z)for(int x=0;x<nx;++x) {
            enqueueExterior(x,0,z);enqueueExterior(x,ny-1,z);
        }
        for(int y=0;y<ny;++y)for(int x=0;x<nx;++x) {
            enqueueExterior(x,y,0);enqueueExterior(x,y,nz-1);
        }
        size_t head=0;
        while(head<queue.size()) {
            const uint32_t id=queue[head++];
            const int x=static_cast<int>(id%static_cast<uint32_t>(nx));
            const int y=static_cast<int>((id/static_cast<uint32_t>(nx))%static_cast<uint32_t>(ny));
            const int z=static_cast<int>(id/(static_cast<uint32_t>(nx)*static_cast<uint32_t>(ny)));
            if(x>0)enqueueExterior(x-1,y,z);
            if(x+1<nx)enqueueExterior(x+1,y,z);
            if(y>0)enqueueExterior(x,y-1,z);
            if(y+1<ny)enqueueExterior(x,y+1,z);
            if(z>0)enqueueExterior(x,y,z-1);
            if(z+1<nz)enqueueExterior(x,y,z+1);
        }
        size_t solidCount=0;
        for(size_t i=0;i<cellCount;++i) {
            if(!exterior[i])solid[i]=1;
            if(solid[i])++solidCount;
        }
        if(solidCount==0)return false;

        // Spatial mask lookup keeps painted protection when the voxel grid changes
        // vertex positions and connectivity.
        const int maskNX=nx,maskNY=ny,maskNZ=nz;
        std::unordered_map<uint64_t,std::vector<uint32_t>> maskBins;
        maskBins.reserve(positions.size()/2+1);
        auto packCell=[](int x,int y,int z)->uint64_t {
            return (static_cast<uint64_t>(static_cast<uint32_t>(x))<<32)|
                   (static_cast<uint64_t>(static_cast<uint32_t>(y))<<16)|
                   static_cast<uint64_t>(static_cast<uint32_t>(z));
        };
        for(uint32_t i=0;i<positions.size();++i) {
            const int x=gridCoord(positions[i],0),y=gridCoord(positions[i],1),z=gridCoord(positions[i],2);
            maskBins[packCell(x,y,z)].push_back(i);
        }
        auto nearestMask=[&](const Vec3& point)->float {
            const int cx=gridCoord(point,0),cy=gridCoord(point,1),cz=gridCoord(point,2);
            float bestDistance=voxelSize*voxelSize*4.0f;
            float bestMask=0.0f;
            for(int z=std::max(0,cz-2);z<=std::min(maskNZ-1,cz+2);++z)
                for(int y=std::max(0,cy-2);y<=std::min(maskNY-1,cy+2);++y)
                    for(int x=std::max(0,cx-2);x<=std::min(maskNX-1,cx+2);++x) {
                        auto found=maskBins.find(packCell(x,y,z));
                        if(found==maskBins.end())continue;
                        for(uint32_t id:found->second) {
                            const Vec3 delta=positions[id]-point;
                            const float distance=dot(delta,delta);
                            if(distance<bestDistance) {
                                bestDistance=distance;
                                bestMask=std::clamp(mask[id],0.0f,1.0f);
                            }
                        }
                    }
            return bestMask;
        };

        std::vector<Vec3> nextPositions;
        std::vector<float> nextMask;
        std::vector<uint32_t> nextIndices;
        std::unordered_map<uint64_t,uint32_t> vertexMap;
        nextPositions.reserve(std::min<size_t>(solidCount/2+1,220000));
        nextMask.reserve(nextPositions.capacity());
        nextIndices.reserve(std::min<size_t>(solidCount*9,900000));
        vertexMap.reserve(std::min<size_t>(solidCount,220000));
        auto getVertex=[&](int x,int y,int z)->uint32_t {
            const uint64_t key=packCell(x,y,z);
            auto found=vertexMap.find(key);
            if(found!=vertexMap.end())return found->second;
            if(nextPositions.size()>=220000)return std::numeric_limits<uint32_t>::max();
            const Vec3 point=origin+Vec3(x*voxelSize,y*voxelSize,z*voxelSize);
            const uint32_t id=static_cast<uint32_t>(nextPositions.size());
            vertexMap.emplace(key,id);
            nextPositions.push_back(point);
            nextMask.push_back(nearestMask(point));
            return id;
        };
        const int faceCorners[6][4][3]={
            {{1,0,0},{1,1,0},{1,1,1},{1,0,1}},
            {{0,0,0},{0,0,1},{0,1,1},{0,1,0}},
            {{0,1,0},{0,1,1},{1,1,1},{1,1,0}},
            {{0,0,0},{1,0,0},{1,0,1},{0,0,1}},
            {{0,0,1},{1,0,1},{1,1,1},{0,1,1}},
            {{0,0,0},{0,1,0},{1,1,0},{1,0,0}}
        };
        const int neighborOffset[6][3]={
            {1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}
        };
        for(int z=0;z<nz;++z)for(int y=0;y<ny;++y)for(int x=0;x<nx;++x) {
            if(!solid[cellIndex(x,y,z)])continue;
            for(int face=0;face<6;++face) {
                const int nxp=x+neighborOffset[face][0];
                const int nyp=y+neighborOffset[face][1];
                const int nzp=z+neighborOffset[face][2];
                if(nxp>=0&&nxp<nx&&nyp>=0&&nyp<ny&&nzp>=0&&nzp<nz&&
                   solid[cellIndex(nxp,nyp,nzp)])continue;
                uint32_t v[4];
                for(int k=0;k<4;++k) {
                    const int* corner=faceCorners[face][k];
                    v[k]=getVertex(x+corner[0],y+corner[1],z+corner[2]);
                    if(v[k]==std::numeric_limits<uint32_t>::max())return false;
                }
                nextIndices.insert(nextIndices.end(),{v[0],v[1],v[2],v[0],v[2],v[3]});
                if(nextIndices.size()>900000)return false;
            }
        }
        if(nextPositions.size()<4||nextIndices.size()<6||nextIndices.size()/3>300000)return false;

        // Construct the replacement as a separate mesh. If allocation or any
        // topology build step fails, the currently active sculpt mesh remains intact.
        SculptMesh rebuilt;
        rebuilt.positions=std::move(nextPositions);
        rebuilt.mask=std::move(nextMask);
        rebuilt.indices=std::move(nextIndices);
        rebuilt.buildAdjacency();
        rebuilt.buildBVH();

        // Two Taubin lambda/mu cycles soften voxel stair-stepping while the
        // negative pass compensates for the shrinkage of ordinary Laplacian
        // smoothing. The topology and transferred mask remain unchanged.
        std::vector<Vec3> smoothed(rebuilt.positions.size());
        auto laplacianPass=[&](float factor) {
            for(size_t i=0;i<rebuilt.positions.size();++i) {
                Vec3 average;
                uint32_t count=0;
                if(i+1<rebuilt.adjacencyOffsets.size()) {
                    for(uint32_t q=rebuilt.adjacencyOffsets[i];q<rebuilt.adjacencyOffsets[i+1];++q) {
                        const uint32_t neighbor=rebuilt.adjacency[q];
                        if(neighbor<rebuilt.positions.size()) {
                            average=average+rebuilt.positions[neighbor];
                            ++count;
                        }
                    }
                }
                smoothed[i]=count
                        ? rebuilt.positions[i]+
                          (average/static_cast<float>(count)-rebuilt.positions[i])*factor
                        : rebuilt.positions[i];
            }
            rebuilt.positions.swap(smoothed);
        };
        for(int iteration=0;iteration<2;++iteration) {
            laplacianPass(0.45f);
            laplacianPass(-0.47f);
        }

        rebuilt.faceSetIds.assign(rebuilt.indices.size()/3,1u);
        rebuilt.activeFaceSet=1;rebuilt.showFaceSets=showFaceSets;
        rebuilt.multiresLevels.clear();rebuilt.activeMultiresLevel=0;
        rebuilt.recalculateNormals();
        rebuilt.buildAdjacency();
        rebuilt.buildChunks();rebuilt.buildBVH();
        *this=std::move(rebuilt);
        return true;
    }

    // Uniform midpoint refinement for the active sculpt surface.
    // Limits are intentionally conservative for mobile memory and GPU upload cost.
    bool subdivideOnce(size_t maxTriangles = 220000) {
        const size_t oldTriangleCount = indices.size() / 3;
        if (positions.empty() || oldTriangleCount == 0 ||
            oldTriangleCount > maxTriangles / 4 ||
            positions.size() > 60000) return false;

        std::unordered_map<uint64_t, uint32_t> edgeVertices;
        edgeVertices.reserve(indices.size());
        std::vector<Vec3> nextPositions = positions;
        std::vector<float> nextMask(positions.size(), 0.0f);
        for (size_t i = 0; i < std::min(mask.size(), nextMask.size()); ++i) nextMask[i] = mask[i];
        nextPositions.reserve(positions.size() + indices.size() / 2);
        nextMask.reserve(nextPositions.capacity());
        if(faceSetIds.size()!=oldTriangleCount)faceSetIds.assign(oldTriangleCount,1u);
        std::vector<uint32_t> nextFaceSets;
        nextFaceSets.reserve(oldTriangleCount*4);
        std::vector<uint32_t> nextIndices;
        nextIndices.reserve(indices.size() * 4);

        auto midpoint = [&](uint32_t a, uint32_t b) -> uint32_t {
            const uint32_t lo = std::min(a, b), hi = std::max(a, b);
            const uint64_t key = (static_cast<uint64_t>(lo) << 32) | hi;
            auto found = edgeVertices.find(key);
            if (found != edgeVertices.end()) return found->second;
            const uint32_t id = static_cast<uint32_t>(nextPositions.size());
            nextPositions.push_back((positions[a] + positions[b]) * 0.5f);
            const float ma = a < mask.size() ? mask[a] : 0.0f;
            const float mb = b < mask.size() ? mask[b] : 0.0f;
            nextMask.push_back((ma + mb) * 0.5f);
            edgeVertices.emplace(key, id);
            return id;
        };

        for (size_t i = 0; i + 2 < indices.size(); i += 3) {
            const uint32_t a = indices[i], b = indices[i + 1], c = indices[i + 2];
            if (a >= positions.size() || b >= positions.size() || c >= positions.size()) return false;
            const uint32_t ab = midpoint(a, b);
            const uint32_t bc = midpoint(b, c);
            const uint32_t ca = midpoint(c, a);
            nextIndices.insert(nextIndices.end(), {
                a, ab, ca, ab, b, bc, ca, bc, c, ab, bc, ca
            });
            const uint32_t setId=faceSetIds[i/3];
            nextFaceSets.insert(nextFaceSets.end(),{setId,setId,setId,setId});
        }

        if (nextPositions.size() > 180000 || nextIndices.size() / 3 > maxTriangles) return false;
        positions.swap(nextPositions);
        mask.swap(nextMask);
        indices.swap(nextIndices);
        faceSetIds.swap(nextFaceSets);
        multiresLevels.clear();activeMultiresLevel=0;
        recalculateNormals();
        buildAdjacency();
        buildChunks();
        buildBVH();
        return true;
    }

    // Topology-preserving multiresolution levels. Child vertices remember
    // their parent interpolation and a displacement, so edits made at a coarse
    // level propagate without discarding the fine sculpt detail.
    bool addMultiresLevel(size_t maxTriangles=220000){
        if(multiresLevels.empty()){
            MultiresLevel base;
            base.positions=positions;base.indices=indices;base.mask=mask;base.faceSets=faceSetIds;
            multiresLevels.push_back(std::move(base));activeMultiresLevel=0;
        }else{
            if(activeMultiresLevel<0||static_cast<size_t>(activeMultiresLevel)>=multiresLevels.size())return false;
            MultiresLevel& active=multiresLevels[static_cast<size_t>(activeMultiresLevel)];
            active.positions=positions;active.indices=indices;active.mask=mask;active.faceSets=faceSetIds;
            multiresLevels.resize(static_cast<size_t>(activeMultiresLevel)+1);
        }
        if(multiresLevels.size()>=5||positions.empty()||indices.empty()||
           indices.size()/3>maxTriangles/4||positions.size()>60000)return false;
        const size_t triangleCount=indices.size()/3;
        if(faceSetIds.size()!=triangleCount)faceSetIds.assign(triangleCount,1u);
        MultiresLevel child;
        child.positions=positions;
        child.mask=mask.size()==positions.size()?mask:std::vector<float>(positions.size(),0.0f);
        child.parentA.resize(positions.size());child.parentB.resize(positions.size());
        std::iota(child.parentA.begin(),child.parentA.end(),0u);
        child.parentB=child.parentA;
        child.positions.reserve(positions.size()+indices.size()/2);
        child.mask.reserve(child.positions.capacity());
        child.parentA.reserve(child.positions.capacity());child.parentB.reserve(child.positions.capacity());
        std::unordered_map<uint64_t,uint32_t> edgeVertices;edgeVertices.reserve(indices.size());
        auto midpoint=[&](uint32_t a,uint32_t b)->uint32_t{
            const uint64_t key=edgeKey(a,b);
            auto found=edgeVertices.find(key);if(found!=edgeVertices.end())return found->second;
            const uint32_t id=static_cast<uint32_t>(child.positions.size());
            child.positions.push_back((positions[a]+positions[b])*0.5f);
            child.mask.push_back((child.mask[a]+child.mask[b])*0.5f);
            child.parentA.push_back(a);child.parentB.push_back(b);
            edgeVertices.emplace(key,id);return id;
        };
        child.indices.reserve(indices.size()*4);child.faceSets.reserve(triangleCount*4);
        for(size_t i=0;i+2<indices.size();i+=3){
            const uint32_t a=indices[i],b=indices[i+1],c=indices[i+2];
            if(a>=positions.size()||b>=positions.size()||c>=positions.size())return false;
            const uint32_t ab=midpoint(a,b),bc=midpoint(b,c),ca=midpoint(c,a);
            child.indices.insert(child.indices.end(),{a,ab,ca,ab,b,bc,ca,bc,c,ab,bc,ca});
            const uint32_t setId=faceSetIds[i/3];
            child.faceSets.insert(child.faceSets.end(),{setId,setId,setId,setId});
        }
        if(child.positions.size()>180000||child.indices.size()/3>maxTriangles)return false;
        child.detail.assign(child.positions.size(),Vec3());
        child.maskDetail.assign(child.positions.size(),0.0f);
        multiresLevels.push_back(std::move(child));
        activeMultiresLevel=static_cast<int>(multiresLevels.size())-1;
        const MultiresLevel& level=multiresLevels.back();
        positions=level.positions;indices=level.indices;mask=level.mask;faceSetIds=level.faceSets;
        recalculateNormals();buildAdjacency();buildChunks();buildBVH();
        return true;
    }

    bool setMultiresLevel(int target){
        if(multiresLevels.empty()||target<0||target>=static_cast<int>(multiresLevels.size()))return false;
        if(target==activeMultiresLevel)return true;
        MultiresLevel& active=multiresLevels[static_cast<size_t>(activeMultiresLevel)];
        active.positions=positions;active.indices=indices;active.mask=mask;active.faceSets=faceSetIds;
        while(activeMultiresLevel>target){
            MultiresLevel& child=multiresLevels[static_cast<size_t>(activeMultiresLevel)];
            MultiresLevel& parent=multiresLevels[static_cast<size_t>(activeMultiresLevel-1)];
            if(child.parentA.size()!=child.positions.size()||child.parentB.size()!=child.positions.size()||
               parent.positions.empty())return false;
            const size_t parentCount=parent.positions.size();
            for(size_t i=0;i<parentCount&&i<child.positions.size();++i){
                parent.positions[i]=child.positions[i];
                if(i<parent.mask.size()&&i<child.mask.size())parent.mask[i]=child.mask[i];
            }
            for(size_t i=0;i<child.positions.size();++i){
                const uint32_t a=child.parentA[i],b=child.parentB[i];
                if(a>=parent.positions.size()||b>=parent.positions.size())return false;
                const Vec3 expected=(parent.positions[a]+parent.positions[b])*0.5f;
                const float ma=a<parent.mask.size()?parent.mask[a]:0.0f;
                const float mb=b<parent.mask.size()?parent.mask[b]:0.0f;
                child.detail[i]=child.positions[i]-expected;
                child.maskDetail[i]=(i<child.mask.size()?child.mask[i]:0.0f)-(ma+mb)*0.5f;
            }
            if(parent.faceSets.size()!=parent.indices.size()/3)
                parent.faceSets.assign(parent.indices.size()/3,1u);
            for(size_t tri=0;tri<parent.faceSets.size();++tri){
                const size_t first=tri*4;
                if(first<child.faceSets.size())parent.faceSets[tri]=child.faceSets[first];
            }
            --activeMultiresLevel;
        }
        while(activeMultiresLevel<target){
            MultiresLevel& parent=multiresLevels[static_cast<size_t>(activeMultiresLevel)];
            MultiresLevel& child=multiresLevels[static_cast<size_t>(activeMultiresLevel+1)];
            if(child.parentA.size()!=child.positions.size()||child.parentB.size()!=child.positions.size()||
               child.detail.size()!=child.positions.size())return false;
            for(size_t i=0;i<child.positions.size();++i){
                const uint32_t a=child.parentA[i],b=child.parentB[i];
                if(a>=parent.positions.size()||b>=parent.positions.size())return false;
                child.positions[i]=(parent.positions[a]+parent.positions[b])*0.5f+child.detail[i];
                const float ma=a<parent.mask.size()?parent.mask[a]:0.0f;
                const float mb=b<parent.mask.size()?parent.mask[b]:0.0f;
                if(i<child.mask.size())child.mask[i]=std::clamp((ma+mb)*0.5f+
                    (i<child.maskDetail.size()?child.maskDetail[i]:0.0f),0.0f,1.0f);
            }
            ++activeMultiresLevel;
        }
        const MultiresLevel& level=multiresLevels[static_cast<size_t>(activeMultiresLevel)];
        positions=level.positions;indices=level.indices;mask=level.mask;faceSetIds=level.faceSets;
        recalculateNormals();buildAdjacency();buildChunks();buildBVH();
        return true;
    }

    void recalculateNormals(){
        normals.assign(positions.size(),Vec3());
        for(size_t i=0;i+2<indices.size();i+=3){
            const uint32_t a=indices[i],b=indices[i+1],c=indices[i+2];
            if(a>=positions.size()||b>=positions.size()||c>=positions.size())continue;
            const Vec3 faceNormal=cross(positions[b]-positions[a],positions[c]-positions[a]);
            normals[a]=normals[a]+faceNormal;
            normals[b]=normals[b]+faceNormal;
            normals[c]=normals[c]+faceNormal;
        }
        for(auto& n:normals)n=normalize(n);
        // A topology rebuild may change the triangle count. Never refit a stale
        // BVH permutation against a different index buffer.
        if(triangleOrder.size()==indices.size()/3&&!bvh.empty()) refitBVH();
        else {
            bvh.clear();
            triangleOrder.clear();
            triangleLeaf.clear();
        }
    }
    bool toMesh(Mesh& out)const{
        if(positions.empty()||indices.empty()||positions.size()!=normals.size())return false;
        std::vector<Vertex> v;v.reserve(positions.size());
        for(size_t i=0;i<positions.size();++i) {
            Vertex vertex(positions[i],normals[i],0.0f,0.0f);
            const float maskValue=i<mask.size()?std::clamp(mask[i],0.0f,1.0f):0.0f;
            Vec3 color(0.82f,0.84f,0.87f);
            if(showFaceSets&&i+1<faceOffsets.size()){
                Vec3 sum;float count=0.0f;
                for(uint32_t q=faceOffsets[i];q<faceOffsets[i+1];++q){
                    const uint32_t triangle=vertexTriangles[q];
                    if(triangle<faceSetIds.size()){sum=sum+faceSetPalette(faceSetIds[triangle]);count+=1.0f;}
                }
                if(count>0.0f)color=sum*(0.72f/count)+color*0.28f;
            }
            color=color*(1.0f-maskValue*0.86f)+Vec3(1.0f,0.16f,0.12f)*(maskValue*0.86f);
            vertex.color=color;v.push_back(vertex);
        }
        out.setData(std::move(v),indices);return out.isValid();
    }
    void releaseGpu(){for(auto& c:chunks)c.release();}
    bool uploadChunks(){
        for(auto& c:chunks){
            if(c.vao&&!c.dirty)continue;
            std::vector<Vertex> verts;std::vector<uint32_t> inds;verts.reserve(c.triangles.size()*3);inds.reserve(c.triangles.size()*3);
            for(uint32_t t:c.triangles)for(int k=0;k<3;k++){
                uint32_t src=indices[t*3+k];uint32_t dst=(uint32_t)verts.size();
                Vertex vertex(positions[src],normals[src],0,0);
                const float maskValue=src<mask.size()?std::clamp(mask[src],0.0f,1.0f):0.0f;
                Vec3 color=showFaceSets&&t<faceSetIds.size()
                    ? faceSetPalette(faceSetIds[t])*0.72f+Vec3(0.82f,0.84f,0.87f)*0.28f
                    : Vec3(0.82f,0.84f,0.87f);
                color=color*(1.0f-maskValue*0.86f)+Vec3(1.0f,0.16f,0.12f)*(maskValue*0.86f);
                vertex.color=color;
                verts.push_back(vertex);inds.push_back(dst);
            }
            bool fresh=!c.vao;
            if(fresh){glGenVertexArrays(1,&c.vao);glGenBuffers(1,&c.vbo);glGenBuffers(1,&c.ibo);}
            glBindVertexArray(c.vao);glBindBuffer(GL_ARRAY_BUFFER,c.vbo);
            if(fresh){glBufferData(GL_ARRAY_BUFFER,verts.size()*sizeof(Vertex),nullptr,GL_DYNAMIC_DRAW);glBufferSubData(GL_ARRAY_BUFFER,0,verts.size()*sizeof(Vertex),verts.data());}
            else if(c.dirty)glBufferSubData(GL_ARRAY_BUFFER,0,verts.size()*sizeof(Vertex),verts.data());
            glEnableVertexAttribArray(0);glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,sizeof(Vertex),(void*)offsetof(Vertex,position));
            glEnableVertexAttribArray(1);glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,sizeof(Vertex),(void*)offsetof(Vertex,normal));
            glEnableVertexAttribArray(2);glVertexAttribPointer(2,2,GL_FLOAT,GL_FALSE,sizeof(Vertex),(void*)offsetof(Vertex,u));
            glEnableVertexAttribArray(3);glVertexAttribPointer(3,3,GL_FLOAT,GL_FALSE,sizeof(Vertex),(void*)offsetof(Vertex,color));
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,c.ibo);
            if(fresh)glBufferData(GL_ELEMENT_ARRAY_BUFFER,inds.size()*sizeof(uint32_t),inds.data(),GL_STATIC_DRAW);
            c.allocated=true;c.indexCount=(GLsizei)inds.size();c.dirty=false;
        }
        glBindVertexArray(0);return true;
    }
private:
    void moveFrom(SculptMesh&& o){
        positions=std::move(o.positions);normals=std::move(o.normals);indices=std::move(o.indices);mask=std::move(o.mask);
        adjacencyOffsets=std::move(o.adjacencyOffsets);adjacency=std::move(o.adjacency);
        faceOffsets=std::move(o.faceOffsets);vertexTriangles=std::move(o.vertexTriangles);
        chunks=std::move(o.chunks);bvh=std::move(o.bvh);triangleOrder=std::move(o.triangleOrder);
        triangleLeaf=std::move(o.triangleLeaf);triangleChunk=std::move(o.triangleChunk);
        faceSetIds=std::move(o.faceSetIds);triangleAdjacencyOffsets=std::move(o.triangleAdjacencyOffsets);
        triangleAdjacency=std::move(o.triangleAdjacency);multiresLevels=std::move(o.multiresLevels);
        activeMultiresLevel=o.activeMultiresLevel;activeFaceSet=o.activeFaceSet;showFaceSets=o.showFaceSets;
        dynamicTopologyPending=o.dynamicTopologyPending;dynamicTopologyMin=o.dynamicTopologyMin;
        dynamicTopologyMax=o.dynamicTopologyMax;dynamicTopologyTargetEdge=o.dynamicTopologyTargetEdge;
        queryVisitStamp=std::move(o.queryVisitStamp);queryVisitCounter=o.queryVisitCounter;
        bvhVisitStamp=std::move(o.bvhVisitStamp);bvhVisitCounter=o.bvhVisitCounter;
        touchedVisitStamp=std::move(o.touchedVisitStamp);touchedVisitCounter=o.touchedVisitCounter;
        touchedVerticesScratch=std::move(o.touchedVerticesScratch);chunkVisitStamp=std::move(o.chunkVisitStamp);
        chunkVisitCounter=o.chunkVisitCounter;dirtyChunksScratch=std::move(o.dirtyChunksScratch);
        affectedScratch=std::move(o.affectedScratch);neighborAverageScratch=std::move(o.neighborAverageScratch);
        o.chunks.clear();
    }
};
}
