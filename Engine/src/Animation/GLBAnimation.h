#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "../Camera/Camera.h"
#include "../Geometry/Mesh.h"

namespace nova {
namespace glb {

struct NodePose {
    std::string name;
    int parent = -1;
    bool matrixMode = false;
    Mat4 localMatrix;
    Vec3 translation;
    Vec3 scale = Vec3(1.0f, 1.0f, 1.0f);
    std::array<float, 4> rotation{{0.0f, 0.0f, 0.0f, 1.0f}};
    std::vector<float> morphWeights;
};

struct AnimationTrack {
    size_t node = 0;
    int path = 0;           // 1 translation, 2 rotation, 3 scale, 4 morph weights
    int interpolation = 0;  // 0 linear, 1 step, 2 cubic spline
    size_t components = 0;
    std::vector<float> times;
    std::vector<float> values;
};

struct AnimationClip {
    std::string name;
    float duration = 0.0f;
    std::vector<AnimationTrack> tracks;
};

struct VertexInfluence {
    std::array<uint32_t, 8> joints{{0,0,0,0,0,0,0,0}};
    std::array<float, 8> weights{{0,0,0,0,0,0,0,0}};
};

struct MorphTarget {
    std::string name;
    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
};

struct MeshBinding {
    uint32_t objectId = 0;
    size_t node = 0;
    Mesh baseMesh;
    std::vector<int> jointNodes;
    std::vector<Mat4> inverseBindMatrices;
    std::vector<VertexInfluence> influences;
    std::vector<MorphTarget> morphTargets;
};

struct Asset {
    std::string name;
    std::vector<NodePose> nodes;
    std::vector<AnimationClip> clips;
    std::vector<MeshBinding> meshes;
    int activeClip = 0;
    float time = 0.0f;
    bool playing = true;
};

inline Mat4 multiply(const Mat4& a, const Mat4& b) {
    Mat4 out;
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            out.m[c * 4 + r] = 0.0f;
            for (int k = 0; k < 4; ++k)
                out.m[c * 4 + r] += a.m[k * 4 + r] * b.m[c * 4 + k];
        }
    }
    return out;
}

inline Mat4 composeTRS(const Vec3& t, const std::array<float, 4>& qIn, const Vec3& s) {
    float x=qIn[0], y=qIn[1], z=qIn[2], w=qIn[3];
    const float qLen = std::sqrt(x*x+y*y+z*z+w*w);
    if (qLen > 1e-8f) { x/=qLen; y/=qLen; z/=qLen; w/=qLen; }
    else { x=0; y=0; z=0; w=1; }
    Mat4 m;
    m.m[0]=(1-2*(y*y+z*z))*s.x; m.m[1]=(2*(x*y+w*z))*s.x; m.m[2]=(2*(x*z-w*y))*s.x;
    m.m[4]=(2*(x*y-w*z))*s.y; m.m[5]=(1-2*(x*x+z*z))*s.y; m.m[6]=(2*(y*z+w*x))*s.y;
    m.m[8]=(2*(x*z+w*y))*s.z; m.m[9]=(2*(y*z-w*x))*s.z; m.m[10]=(1-2*(x*x+y*y))*s.z;
    m.m[12]=t.x; m.m[13]=t.y; m.m[14]=t.z;
    return m;
}

inline Vec3 transformPoint(const Mat4& m, const Vec3& p) {
    const float x=m.m[0]*p.x+m.m[4]*p.y+m.m[8]*p.z+m.m[12];
    const float y=m.m[1]*p.x+m.m[5]*p.y+m.m[9]*p.z+m.m[13];
    const float z=m.m[2]*p.x+m.m[6]*p.y+m.m[10]*p.z+m.m[14];
    const float w=m.m[3]*p.x+m.m[7]*p.y+m.m[11]*p.z+m.m[15];
    if (std::fabs(w)>1e-8f && std::fabs(w-1.0f)>1e-6f) return Vec3(x/w,y/w,z/w);
    return Vec3(x,y,z);
}

inline Vec3 transformVector(const Mat4& m, const Vec3& v) {
    return Vec3(m.m[0]*v.x+m.m[4]*v.y+m.m[8]*v.z,
                m.m[1]*v.x+m.m[5]*v.y+m.m[9]*v.z,
                m.m[2]*v.x+m.m[6]*v.y+m.m[10]*v.z);
}

inline bool invert(const Mat4& input, Mat4& output) {
    float a[4][8]{};
    for (int r=0;r<4;++r) {
        for (int c=0;c<4;++c) a[r][c]=input.m[c*4+r];
        a[r][r+4]=1.0f;
    }
    for (int c=0;c<4;++c) {
        int pivot=c;
        for (int r=c+1;r<4;++r)
            if (std::fabs(a[r][c])>std::fabs(a[pivot][c])) pivot=r;
        if (std::fabs(a[pivot][c])<1e-9f) return false;
        if (pivot!=c) for (int k=0;k<8;++k) std::swap(a[pivot][k],a[c][k]);
        const float d=a[c][c];
        for (int k=0;k<8;++k) a[c][k]/=d;
        for (int r=0;r<4;++r) if (r!=c) {
            const float f=a[r][c];
            for (int k=0;k<8;++k) a[r][k]-=f*a[c][k];
        }
    }
    for (int r=0;r<4;++r) for (int c=0;c<4;++c) output.m[c*4+r]=a[r][c+4];
    return true;
}

inline Mat4 inverseTranspose(const Mat4& matrix) {
    Mat4 inverseMatrix;
    if(!invert(matrix,inverseMatrix)) return Mat4{};
    Mat4 result;
    for(int c=0;c<4;++c) for(int r=0;r<4;++r)
        result.m[c*4+r]=inverseMatrix.m[r*4+c];
    result.m[12]=result.m[13]=result.m[14]=0.0f;
    result.m[3]=result.m[7]=result.m[11]=0.0f;
    result.m[15]=1.0f;
    return result;
}

inline void computeWorldMatrices(const std::vector<NodePose>& nodes, std::vector<Mat4>& world) {
    world.assign(nodes.size(), Mat4{});
    std::vector<uint8_t> state(nodes.size(), 0);
    auto visit = [&](auto&& self, size_t index) -> void {
        if (index>=nodes.size() || state[index]==2) return;
        if (state[index]==1) { world[index]=nodes[index].matrixMode ? nodes[index].localMatrix :
            composeTRS(nodes[index].translation,nodes[index].rotation,nodes[index].scale); state[index]=2; return; }
        state[index]=1;
        const NodePose& node=nodes[index];
        const Mat4 local=node.matrixMode ? node.localMatrix : composeTRS(node.translation,node.rotation,node.scale);
        if (node.parent>=0 && static_cast<size_t>(node.parent)<nodes.size()) {
            self(self,static_cast<size_t>(node.parent));
            world[index]=multiply(world[static_cast<size_t>(node.parent)],local);
        } else world[index]=local;
        state[index]=2;
    };
    for (size_t i=0;i<nodes.size();++i) visit(visit,i);
}

inline std::vector<float> sampleTrack(const AnimationTrack& track, float time) {
    const size_t keys=track.times.size(), components=track.components;
    if (!keys || !components || track.values.empty()) return {};
    auto valueAt = [&](size_t key, size_t component, int tangent) -> float {
        if (track.interpolation==2) {
            const size_t offset=(key*3+static_cast<size_t>(tangent))*components+component;
            return offset<track.values.size()?track.values[offset]:0.0f;
        }
        const size_t offset=key*components+component;
        return offset<track.values.size()?track.values[offset]:0.0f;
    };
    if (time<=track.times.front()) {
        std::vector<float> out(components);
        for(size_t c=0;c<components;++c) out[c]=valueAt(0,c,track.interpolation==2?1:0);
        return out;
    }
    if (time>=track.times.back()) {
        std::vector<float> out(components);
        for(size_t c=0;c<components;++c) out[c]=valueAt(keys-1,c,track.interpolation==2?1:0);
        return out;
    }
    size_t right=1;
    while(right<keys && track.times[right]<=time) ++right;
    const size_t left=right-1;
    const float t0=track.times[left], t1=track.times[right];
    const float dt=std::max(1e-8f,t1-t0);
    const float u=std::clamp((time-t0)/dt,0.0f,1.0f);
    std::vector<float> out(components);
    if (track.interpolation==1) {
        for(size_t c=0;c<components;++c) out[c]=valueAt(left,c,0);
    } else if (track.interpolation==2) {
        const float u2=u*u, u3=u2*u;
        const float h00=2*u3-3*u2+1, h10=u3-2*u2+u;
        const float h01=-2*u3+3*u2, h11=u3-u2;
        for(size_t c=0;c<components;++c)
            out[c]=h00*valueAt(left,c,1)+h10*dt*valueAt(left,c,2)+
                   h01*valueAt(right,c,1)+h11*dt*valueAt(right,c,0);
    } else {
        for(size_t c=0;c<components;++c)
            out[c]=valueAt(left,c,0)+(valueAt(right,c,0)-valueAt(left,c,0))*u;
    }
    return out;
}

inline void normalizeQuaternion(std::array<float,4>& q) {
    const float len=std::sqrt(q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3]);
    if(len>1e-8f) for(float& v:q) v/=len;
    else q={{0,0,0,1}};
}

inline std::array<float,4> sampleQuaternionLinear(const AnimationTrack& track, float time) {
    std::array<float,4> result{{0,0,0,1}};
    if(track.components<4 || track.times.empty() || track.values.size()<track.times.size()*4)
        return result;
    const size_t count=track.times.size();
    auto key=[&](size_t index) {
        std::array<float,4> q{{
            track.values[index*track.components],
            track.values[index*track.components+1],
            track.values[index*track.components+2],
            track.values[index*track.components+3]
        }};
        normalizeQuaternion(q);
        return q;
    };
    if(count==1 || time<=track.times.front()) return key(0);
    if(time>=track.times.back()) return key(count-1);
    size_t right=1;
    while(right<count && track.times[right]<time) ++right;
    const size_t left=right-1;
    const float span=std::max(1e-8f,track.times[right]-track.times[left]);
    const float t=std::clamp((time-track.times[left])/span,0.0f,1.0f);
    const auto a=key(left);
    auto b=key(right);
    float cosine=a[0]*b[0]+a[1]*b[1]+a[2]*b[2]+a[3]*b[3];
    if(cosine<0.0f) {
        cosine=-cosine;
        for(float& v:b) v=-v;
    }
    if(cosine>0.9995f) {
        for(size_t i=0;i<4;++i) result[i]=a[i]+(b[i]-a[i])*t;
    } else {
        const float angle=std::acos(std::clamp(cosine,-1.0f,1.0f));
        const float sine=std::sin(angle);
        if(std::fabs(sine)<1e-8f) return a;
        const float wa=std::sin((1.0f-t)*angle)/sine;
        const float wb=std::sin(t*angle)/sine;
        for(size_t i=0;i<4;++i) result[i]=a[i]*wa+b[i]*wb;
    }
    normalizeQuaternion(result);
    return result;
}

} // namespace glb
} // namespace nova
