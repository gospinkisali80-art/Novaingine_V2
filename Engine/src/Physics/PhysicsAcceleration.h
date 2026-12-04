#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <utility>
#include <vector>
#include "../Geometry/Mesh.h"
#include "PhysicsCollision.h"

namespace nova { namespace physics {
inline bool overlapsAabb(const Aabb& a,const Aabb& b) {
    return a.minimum.x<=b.maximum.x && a.maximum.x>=b.minimum.x &&
           a.minimum.y<=b.maximum.y && a.maximum.y>=b.minimum.y &&
           a.minimum.z<=b.maximum.z && a.maximum.z>=b.minimum.z;
}
class StaticTriangleBvh {
public:
    void build(const Mesh& mesh) {
        nodes_.clear(); triangleOffsets_.clear();
        const auto& ix=mesh.getIndices(); const auto& v=mesh.getVertices();
        for(size_t i=0;i+2<ix.size();i+=3)
            if(ix[i]<v.size()&&ix[i+1]<v.size()&&ix[i+2]<v.size())
                triangleOffsets_.push_back(static_cast<uint32_t>(i));
        if(!triangleOffsets_.empty()) buildNode(mesh,0,triangleOffsets_.size());
    }
    bool empty() const { return nodes_.empty(); }
    size_t triangleCount() const { return triangleOffsets_.size(); }
    void query(const Aabb& bounds,std::vector<uint32_t>& out) const {
        out.clear(); if(!nodes_.empty()) queryNode(0,bounds,out);
    }
private:
    struct Node { Aabb bounds; uint32_t left=0,right=0,begin=0,count=0; bool leaf()const{return count!=0;} };
    std::vector<Node> nodes_;
    std::vector<uint32_t> triangleOffsets_;
    static Aabb emptyBounds() {
        const float inf=3.402823466e+38F;
        return {Vec3(inf,inf,inf),Vec3(-inf,-inf,-inf)};
    }
    static void expand(Aabb& b,const Vec3& p) {
        b.minimum.x=std::min(b.minimum.x,p.x); b.minimum.y=std::min(b.minimum.y,p.y); b.minimum.z=std::min(b.minimum.z,p.z);
        b.maximum.x=std::max(b.maximum.x,p.x); b.maximum.y=std::max(b.maximum.y,p.y); b.maximum.z=std::max(b.maximum.z,p.z);
    }
    static Vec3 centroid(const Mesh& m,uint32_t off) {
        const auto& ix=m.getIndices(); const auto& v=m.getVertices();
        return (v[ix[off]].position+v[ix[off+1]].position+v[ix[off+2]].position)/3.0f;
    }
    Aabb triBounds(const Mesh& m,uint32_t off) const {
        const auto& ix=m.getIndices(); const auto& v=m.getVertices(); Aabb b=emptyBounds();
        expand(b,v[ix[off]].position); expand(b,v[ix[off+1]].position); expand(b,v[ix[off+2]].position); return b;
    }
    uint32_t buildNode(const Mesh& m,size_t begin,size_t end) {
        const uint32_t n=static_cast<uint32_t>(nodes_.size()); nodes_.push_back(Node{});
        Aabb b=emptyBounds(),centers=emptyBounds();
        for(size_t i=begin;i<end;i++){const Aabb t=triBounds(m,triangleOffsets_[i]);expand(b,t.minimum);expand(b,t.maximum);expand(centers,centroid(m,triangleOffsets_[i]));}
        nodes_[n].bounds=b; const size_t count=end-begin;
        if(count<=6){nodes_[n].begin=static_cast<uint32_t>(begin);nodes_[n].count=static_cast<uint32_t>(count);return n;}
        const Vec3 e=centers.maximum-centers.minimum;
        int axis=e.y>e.x?1:0; if((axis==0?e.x:e.y)<e.z)axis=2;
        const size_t middle=begin+count/2;
        std::nth_element(triangleOffsets_.begin()+static_cast<std::ptrdiff_t>(begin),
            triangleOffsets_.begin()+static_cast<std::ptrdiff_t>(middle),
            triangleOffsets_.begin()+static_cast<std::ptrdiff_t>(end),
            [&](uint32_t a,uint32_t c){const Vec3 x=centroid(m,a),y=centroid(m,c);return axis==0?x.x<y.x:axis==1?x.y<y.y:x.z<y.z;});
        const uint32_t l=buildNode(m,begin,middle),r=buildNode(m,middle,end);
        nodes_[n].left=l;nodes_[n].right=r;return n;
    }
    void queryNode(uint32_t n,const Aabb& b,std::vector<uint32_t>& out)const {
        if (n >= nodes_.size()) return;
        const Node& node = nodes_[n];
        if (!overlapsAabb(node.bounds, b)) return;
        if(node.leaf()){for(uint32_t i=0;i<node.count;i++)out.push_back(triangleOffsets_[node.begin+i]);return;}
        queryNode(node.left,b,out);queryNode(node.right,b,out);
    }
};
inline std::vector<std::pair<size_t,size_t>> sweepAndPrune(const std::vector<Aabb>& bounds) {
    std::vector<size_t> order(bounds.size());std::iota(order.begin(),order.end(),size_t{0});
    std::sort(order.begin(),order.end(),[&](size_t a,size_t b){return bounds[a].minimum.x<bounds[b].minimum.x;});
    std::vector<std::pair<size_t,size_t>> pairs;
    for(size_t i=0;i<order.size();i++){const size_t a=order[i];
        for(size_t j=i+1;j<order.size();j++){const size_t b=order[j];if(bounds[b].minimum.x>bounds[a].maximum.x)break;
            if(bounds[a].minimum.y<=bounds[b].maximum.y&&bounds[a].maximum.y>=bounds[b].minimum.y&&
               bounds[a].minimum.z<=bounds[b].maximum.z&&bounds[a].maximum.z>=bounds[b].minimum.z)
                pairs.emplace_back(std::min(a,b),std::max(a,b));
        }
    } return pairs;
}
} } // namespace nova::physics
