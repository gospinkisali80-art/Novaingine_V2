#pragma once

#include <GLES3/gl3.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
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
    }

    void buildChunks(){
        for(auto& c:chunks)c.release(); chunks.clear();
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
        return changed;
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
        }

        if (nextPositions.size() > 180000 || nextIndices.size() / 3 > maxTriangles) return false;
        positions.swap(nextPositions);
        mask.swap(nextMask);
        indices.swap(nextIndices);
        recalculateNormals();
        buildAdjacency();
        buildChunks();
        buildBVH();
        return true;
    }

    void recalculateNormals(){
        normals.assign(positions.size(),Vec3());
        for(size_t i=0;i+2<indices.size();i+=3){uint32_t a=indices[i],b=indices[i+1],c=indices[i+2];Vec3 n=cross(positions[b]-positions[a],positions[c]-positions[a]);normals[a]=normals[a]+n;normals[b]=normals[b]+n;normals[c]=normals[c]+n;}
        for(auto& n:normals)n=normalize(n);
        refitBVH();
    }
    bool toMesh(Mesh& out)const{
        if(positions.empty()||indices.empty()||positions.size()!=normals.size())return false;
        std::vector<Vertex> v;v.reserve(positions.size());
        for(size_t i=0;i<positions.size();++i) {
            Vertex vertex(positions[i],normals[i],0.0f,0.0f);
            const float maskValue=i<mask.size()?std::clamp(mask[i],0.0f,1.0f):0.0f;
            // Display protected geometry with a soft red overlay, matching sculpt mask conventions.
            vertex.color=Vec3(1.0f,1.0f-maskValue*0.84f,1.0f-maskValue*0.88f);
            v.push_back(vertex);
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
                vertex.color=Vec3(1.0f,1.0f-maskValue*0.84f,1.0f-maskValue*0.88f);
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
    void moveFrom(SculptMesh&& o){positions=std::move(o.positions);normals=std::move(o.normals);indices=std::move(o.indices);mask=std::move(o.mask);adjacencyOffsets=std::move(o.adjacencyOffsets);adjacency=std::move(o.adjacency);faceOffsets=std::move(o.faceOffsets);vertexTriangles=std::move(o.vertexTriangles);chunks=std::move(o.chunks);bvh=std::move(o.bvh);triangleOrder=std::move(o.triangleOrder);triangleLeaf=std::move(o.triangleLeaf);triangleChunk=std::move(o.triangleChunk);queryVisitStamp=std::move(o.queryVisitStamp);queryVisitCounter=o.queryVisitCounter;bvhVisitStamp=std::move(o.bvhVisitStamp);bvhVisitCounter=o.bvhVisitCounter;touchedVisitStamp=std::move(o.touchedVisitStamp);touchedVisitCounter=o.touchedVisitCounter;touchedVerticesScratch=std::move(o.touchedVerticesScratch);chunkVisitStamp=std::move(o.chunkVisitStamp);chunkVisitCounter=o.chunkVisitCounter;dirtyChunksScratch=std::move(o.dirtyChunksScratch);affectedScratch=std::move(o.affectedScratch);neighborAverageScratch=std::move(o.neighborAverageScratch);o.chunks.clear();}
};
}
